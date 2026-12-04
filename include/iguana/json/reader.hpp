#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#include "iguana/codec/codec.hpp"
#include "iguana/codec/cursor.hpp"
#include "iguana/core/charconv.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/core/utf8.hpp"
#include "iguana/json/options.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"

namespace iguana::json::detail {

template <bool IsJson5 = false, typename Opts = read_options>
[[nodiscard]] inline expected<void, error> skip_ws_and_comments_ex(
    codec::text_cursor& cur, const Opts& opts) noexcept {
  constexpr bool comments_enabled = IsJson5 ? true : false;
  auto allow_comments = [&]() noexcept -> bool {
    if constexpr (IsJson5) {
      return true;
    }
    else {
      return opts.allow_comments;
    }
  };
  (void)comments_enabled;

  while (!cur.eof()) {
    const unsigned char c = static_cast<unsigned char>(cur.peek());
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      cur.advance();
      continue;
    }
    if constexpr (IsJson5) {
      if (c == '\v' || c == '\f') {
        cur.advance();
        continue;
      }
      // U+00A0 NBSP (\xC2\xA0)
      if (c == 0xC2u && cur.remaining() >= 2 &&
          static_cast<unsigned char>(cur.peek(1)) == 0xA0u) {
        cur.advance(2);
        continue;
      }
      // U+2028 / U+2029 (\xE2\x80\xA8 / \xE2\x80\xA9)
      if (c == 0xE2u && cur.remaining() >= 3 &&
          static_cast<unsigned char>(cur.peek(1)) == 0x80u) {
        const unsigned char b2 = static_cast<unsigned char>(cur.peek(2));
        if (b2 == 0xA8u || b2 == 0xA9u) {
          cur.advance(3);
          continue;
        }
      }
    }
    if (allow_comments() && c == '/') {
      const char next = cur.peek(1);
      if (next == '/') {
        cur.advance(2);
        while (!cur.eof()) {
          const unsigned char lc = static_cast<unsigned char>(cur.peek());
          if (lc == '\n' || lc == '\r') {
            break;
          }
          if constexpr (IsJson5) {
            if (lc == 0xE2u && cur.remaining() >= 3 &&
                static_cast<unsigned char>(cur.peek(1)) == 0x80u) {
              const unsigned char b2 = static_cast<unsigned char>(cur.peek(2));
              if (b2 == 0xA8u || b2 == 0xA9u) {
                break;
              }
            }
          }
          cur.advance();
        }
        continue;
      }
      if (next == '*') {
        cur.advance(2);
        bool closed = false;
        while (!cur.eof()) {
          if (cur.peek() == '*' && cur.peek(1) == '/') {
            cur.advance(2);
            closed = true;
            break;
          }
          cur.advance();
        }
        if (!closed) {
          return cur.make_err(errc::invalid_comment,
                              "unterminated block comment");
        }
        continue;
      }
      return cur.make_err(errc::invalid_comment, "invalid comment syntax");
    }
    break;
  }
  return {};
}

[[nodiscard]] inline expected<void, error> skip_ws_and_comments(
    codec::text_cursor& cur, const read_options& opts) noexcept {
  return skip_ws_and_comments_ex<false>(cur, opts);
}

template <bool IsJson5 = false, typename Opts = read_options>
[[nodiscard]] IGUANA_FORCE_INLINE bool skip_ws_fast(
    codec::text_cursor& cur, const Opts& opts, error& err) noexcept {
  if constexpr (!IsJson5) {
    if (!opts.allow_comments) [[likely]] {
      cur.skip_ascii_ws();
      return true;
    }
  }
  auto ws = skip_ws_and_comments_ex<IsJson5>(cur, opts);
  if (!ws) [[unlikely]] {
    err = std::move(ws).error();
    return false;
  }
  return true;
}

[[nodiscard]] IGUANA_FORCE_INLINE uint64_t
swar_json_string_stop(uint64_t word) noexcept {
  constexpr uint64_t high_bits = 0x8080808080808080ULL;
  constexpr uint64_t lo_mask = 0x7F7F7F7F7F7F7F7FULL;
  constexpr uint64_t sub_20 = 0x2020202020202020ULL;
  constexpr uint64_t ones = 0x0101010101010101ULL;
  constexpr uint64_t quotes = 0x2222222222222222ULL;
  constexpr uint64_t slashes = 0x5C5C5C5C5C5C5C5CULL;

  const uint64_t ctrl = (((word & lo_mask) - sub_20) & ~word & high_bits);
  const uint64_t xq = word ^ quotes;
  const uint64_t has_q = ((xq - ones) & ~xq & high_bits);
  const uint64_t xs = word ^ slashes;
  const uint64_t has_s = ((xs - ones) & ~xs & high_bits);
  return ctrl | has_q | has_s;
}

// Reads a JSON/JSON5 string literal. If it has no escapes, returns a zero-copy
// view over the input and leaves `scratch` untouched. Otherwise unescapes into
// `scratch` and returns a view into `scratch`.
template <bool IsJson5 = false>
[[nodiscard]] inline expected<std::pair<std::string_view, bool>, error>
scan_json_string_ex(codec::text_cursor& cur, std::string& scratch) {
  if constexpr (!IsJson5) {
    if (!cur.consume('"')) [[unlikely]] {
      return cur.make_err(errc::expected_quote,
                          "expected '\"' for JSON string");
    }
    const char* run_start = cur.cur();
    const char* p = run_start;
    const char* const end = cur.end();
    bool has_escapes = false;
    if (!scratch.empty()) {
      scratch.clear();
    }

    while (true) {
      while (static_cast<size_t>(end - p) >= 8u) {
        uint64_t word = 0;
        std::memcpy(&word, p, 8);
        const uint64_t mask = swar_json_string_stop(word);
        if (mask != 0) {
          if constexpr (std::endian::native == std::endian::little) {
            p += static_cast<size_t>(std::countr_zero(mask) >> 3);
          }
          break;
        }
        p += 8;
      }

      while (p < end) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if (c == '"') {
          const std::string_view tail(
              run_start, static_cast<size_t>(p - run_start));
          cur.set_cur(p + 1);
          if (!has_escapes) [[likely]] {
            return std::pair<std::string_view, bool>{tail, false};
          }
          scratch.append(tail);
          return std::pair<std::string_view, bool>{scratch, true};
        }
        if (c < 0x20u) [[unlikely]] {
          cur.set_cur(p);
          return cur.make_err(errc::unescaped_control_char,
                              "unescaped control character in JSON string");
        }
        if (c == '\\') {
          has_escapes = true;
          scratch.append(run_start, static_cast<size_t>(p - run_start));
          ++p;
          if (p >= end) [[unlikely]] {
            cur.set_cur(p);
            return cur.make_err(errc::invalid_escape,
                                "incomplete escape sequence in string");
          }
          const char esc = *p++;
          switch (esc) {
            case '"':
              scratch.push_back('"');
              break;
            case '\\':
              scratch.push_back('\\');
              break;
            case '/':
              scratch.push_back('/');
              break;
            case 'b':
              scratch.push_back('\b');
              break;
            case 'f':
              scratch.push_back('\f');
              break;
            case 'n':
              scratch.push_back('\n');
              break;
            case 'r':
              scratch.push_back('\r');
              break;
            case 't':
              scratch.push_back('\t');
              break;
            case 'u': {
              auto ures = iguana::detail::decode_unicode_escape(
                  p, end, cur.begin(), scratch);
              if (!ures) [[unlikely]] {
                cur.set_cur(p);
                return unexpected<error>(std::move(ures).error());
              }
              break;
            }
            default:
              cur.set_cur(p);
              return cur.make_err(errc::invalid_escape, "invalid JSON escape");
          }
          run_start = p;
          break;
        }
        ++p;
      }
      if (p >= end) [[unlikely]] {
        cur.set_cur(p);
        return cur.make_err(errc::expected_quote, "unterminated JSON string");
      }
    }
  }
  else {
  const char quote = cur.peek();
  if (quote != '"' && quote != '\'') {
    return cur.make_err(errc::expected_quote,
                        "expected '\"' or '\'' for JSON5 string");
  }
  cur.advance();
  const char* run_start = cur.cur();
  bool has_escapes = false;
  if (!scratch.empty()) {
    scratch.clear();
  }

  while (!cur.eof()) {
    const unsigned char c = static_cast<unsigned char>(cur.peek());
    if (static_cast<char>(c) == quote) {
      const auto tail = cur.view_from(run_start);
      cur.advance();
      if (!has_escapes) {
        return std::pair<std::string_view, bool>{tail, false};
      }
      scratch.append(tail);
      return std::pair<std::string_view, bool>{scratch, true};
    }
    if constexpr (!IsJson5) {
      if (c < 0x20u) {
        return cur.make_err(errc::unescaped_control_char,
                            "unescaped control character in JSON string");
      }
    }
    else {
      if (c == '\n' || c == '\r') {
        return cur.make_err(errc::unescaped_control_char,
                            "unescaped newline in JSON5 string");
      }
      if (c == 0xE2u && cur.remaining() >= 3 &&
          static_cast<unsigned char>(cur.peek(1)) == 0x80u) {
        const unsigned char b2 = static_cast<unsigned char>(cur.peek(2));
        if (b2 == 0xA8u || b2 == 0xA9u) {
          return cur.make_err(errc::unescaped_control_char,
                              "unescaped line separator in JSON5 string");
        }
      }
    }
    if (c == '\\') {
      has_escapes = true;
      scratch.append(cur.view_from(run_start));
      cur.advance();
      if (cur.eof()) {
        return cur.make_err(errc::invalid_escape,
                            "incomplete escape sequence in string");
      }
      const unsigned char esc = static_cast<unsigned char>(cur.peek());
      cur.advance();
      if constexpr (IsJson5) {
        if (esc == '\n') {
          run_start = cur.cur();
          continue;
        }
        if (esc == '\r') {
          (void)cur.consume('\n');
          run_start = cur.cur();
          continue;
        }
        if (esc == 0xE2u && cur.remaining() >= 2 &&
            static_cast<unsigned char>(cur.peek()) == 0x80u) {
          const unsigned char b2 = static_cast<unsigned char>(cur.peek(1));
          if (b2 == 0xA8u || b2 == 0xA9u) {
            cur.advance(2);
            run_start = cur.cur();
            continue;
          }
        }
      }
      switch (static_cast<char>(esc)) {
        case '"':
          scratch.push_back('"');
          break;
        case '\\':
          scratch.push_back('\\');
          break;
        case '/':
          scratch.push_back('/');
          break;
        case 'b':
          scratch.push_back('\b');
          break;
        case 'f':
          scratch.push_back('\f');
          break;
        case 'n':
          scratch.push_back('\n');
          break;
        case 'r':
          scratch.push_back('\r');
          break;
        case 't':
          scratch.push_back('\t');
          break;
        case 'u': {
          const char* p = cur.cur();
          auto ures = iguana::detail::decode_unicode_escape(
              p, cur.end(), cur.begin(), scratch);
          cur.set_cur(p);
          if (!ures) {
            return unexpected<error>(std::move(ures).error());
          }
          break;
        }
        default:
          if constexpr (IsJson5) {
            if (esc == '\'') {
              scratch.push_back('\'');
            }
            else if (esc == 'v') {
              scratch.push_back('\v');
            }
            else if (esc == '0') {
              if (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
                return cur.make_err(
                    errc::invalid_escape,
                    "\\0 cannot be followed by a decimal digit in JSON5");
              }
              scratch.push_back('\0');
            }
            else if (esc == 'x') {
              if (cur.remaining() < 2) {
                return cur.make_err(errc::invalid_escape,
                                    "incomplete \\xXX escape in JSON5");
              }
              const int h1 = iguana::detail::hex_digit_value(
                  static_cast<unsigned char>(cur.peek()));
              const int h2 = iguana::detail::hex_digit_value(
                  static_cast<unsigned char>(cur.peek(1)));
              if (h1 < 0 || h2 < 0) {
                return cur.make_err(errc::invalid_escape,
                                    "invalid hex digit in \\xXX escape");
              }
              cur.advance(2);
              char ubuf[4];
              const size_t un = iguana::detail::encode_utf8(
                  static_cast<uint32_t>((h1 << 4) | h2), ubuf);
              scratch.append(ubuf, un);
            }
            else if (esc >= '1' && esc <= '9') {
              return cur.make_err(errc::invalid_escape,
                                  "numeric escape not allowed in JSON5");
            }
            else {
              scratch.push_back(static_cast<char>(esc));
            }
          }
          else {
            return cur.make_err(errc::invalid_escape, "invalid JSON escape");
          }
          break;
      }
      run_start = cur.cur();
      continue;
    }
    cur.advance();
  }
  return cur.make_err(errc::expected_quote, "unterminated JSON string");
  }
}

[[nodiscard]] inline expected<std::pair<std::string_view, bool>, error>
scan_json_string(codec::text_cursor& cur, std::string& scratch) {
  return scan_json_string_ex<false>(cur, scratch);
}

[[nodiscard]] inline bool is_json5_ident_start_ascii(unsigned char c) noexcept {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
         c == '$';
}

[[nodiscard]] inline bool is_json5_ident_cont_ascii(unsigned char c) noexcept {
  return is_json5_ident_start_ascii(c) || (c >= '0' && c <= '9');
}

[[nodiscard]] inline bool is_json5_utf8_ws_at(
    const codec::text_cursor& cur) noexcept {
  const unsigned char c = static_cast<unsigned char>(cur.peek());
  if (c == 0xC2u && cur.remaining() >= 2 &&
      static_cast<unsigned char>(cur.peek(1)) == 0xA0u) {
    return true;
  }
  if (c == 0xE2u && cur.remaining() >= 3 &&
      static_cast<unsigned char>(cur.peek(1)) == 0x80u) {
    const unsigned char b2 = static_cast<unsigned char>(cur.peek(2));
    return b2 == 0xA8u || b2 == 0xA9u;
  }
  return false;
}

template <bool IsJson5>
[[nodiscard]] inline expected<std::pair<std::string_view, bool>, error>
scan_json_key_ex(codec::text_cursor& cur, std::string& scratch) {
  if constexpr (!IsJson5) {
    return scan_json_string_ex<false>(cur, scratch);
  }
  else {
    if (cur.peek() == '"' || cur.peek() == '\'') {
      return scan_json_string_ex<true>(cur, scratch);
    }
    if (cur.eof()) {
      return cur.make_err(errc::unexpected_eof, "expected JSON5 object key");
    }
    const char* start = cur.cur();
    bool has_escapes = false;
    if (!scratch.empty()) scratch.clear();
    bool first = true;

    while (!cur.eof()) {
      const unsigned char c = static_cast<unsigned char>(cur.peek());
      if (c == '\\') {
        if (!has_escapes) {
          scratch.append(cur.view_from(start));
          has_escapes = true;
        }
        cur.advance();
        if (!cur.consume('u')) {
          return cur.make_err(
              errc::invalid_escape,
              "only \\uXXXX escapes are allowed in unquoted JSON5 keys");
        }
        const char* p = cur.cur();
        auto ures = iguana::detail::decode_unicode_escape(
            p, cur.end(), cur.begin(), scratch);
        cur.set_cur(p);
        if (!ures) {
          return unexpected<error>(std::move(ures).error());
        }
        first = false;
        continue;
      }
      if (c < 0x80u) {
        const bool ok = first ? is_json5_ident_start_ascii(c)
                              : is_json5_ident_cont_ascii(c);
        if (!ok) {
          break;
        }
        if (has_escapes) {
          scratch.push_back(static_cast<char>(c));
        }
        cur.advance();
        first = false;
        continue;
      }
      if (is_json5_utf8_ws_at(cur)) {
        break;
      }
      // UTF-8 multi-byte code point
      if (has_escapes) {
        scratch.push_back(static_cast<char>(c));
      }
      cur.advance();
      while (!cur.eof() &&
             (static_cast<unsigned char>(cur.peek()) & 0xC0u) == 0x80u) {
        if (has_escapes) {
          scratch.push_back(cur.peek());
        }
        cur.advance();
      }
      first = false;
    }

    if (first) {
      return cur.make_err(errc::expected_quote,
                          "expected quoted or identifier key in JSON5");
    }
    if (has_escapes) {
      return std::pair<std::string_view, bool>{scratch, true};
    }
    return std::pair<std::string_view, bool>{cur.view_from(start), false};
  }
}

[[nodiscard]] inline expected<std::string_view, error> scan_json_number_token(
    codec::text_cursor& cur) noexcept {
  const char* start = cur.cur();
  if (cur.eof()) {
    return cur.make_err(errc::unexpected_eof, "expected JSON number");
  }
  if (cur.peek() == '-') {
    cur.advance();
    if (cur.eof()) {
      return cur.make_err(errc::invalid_number, "expected digit after '-'");
    }
  }
  if (cur.peek() == '0') {
    cur.advance();
    if (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
      return cur.make_err(errc::invalid_number,
                          "leading zeros are not allowed in JSON numbers");
    }
  }
  else if (cur.peek() >= '1' && cur.peek() <= '9') {
    while (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
      cur.advance();
    }
  }
  else {
    return cur.make_err(errc::invalid_number, "invalid JSON number");
  }

  if (!cur.eof() && cur.peek() == '.') {
    cur.advance();
    if (cur.eof() || cur.peek() < '0' || cur.peek() > '9') {
      return cur.make_err(errc::invalid_number,
                          "expected digit after decimal point");
    }
    while (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
      cur.advance();
    }
  }

  if (!cur.eof() && (cur.peek() == 'e' || cur.peek() == 'E')) {
    cur.advance();
    if (!cur.eof() && (cur.peek() == '+' || cur.peek() == '-')) {
      cur.advance();
    }
    if (cur.eof() || cur.peek() < '0' || cur.peek() > '9') {
      return cur.make_err(errc::invalid_number,
                          "expected exponent digits in JSON number");
    }
    while (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
      cur.advance();
    }
  }
  return cur.view_from(start);
}

template <bool IsJson5>
[[nodiscard]] inline expected<void, error> skip_json5_number(
    codec::text_cursor& cur) noexcept {
  if (cur.peek() == '+' || cur.peek() == '-') {
    cur.advance();
    if (cur.eof()) {
      return cur.make_err(errc::invalid_number, "expected number after sign");
    }
  }
  if (cur.consume("NaN") || cur.consume("Infinity")) {
    return {};
  }
  if (cur.peek() == '0' && (cur.peek(1) == 'x' || cur.peek(1) == 'X')) {
    cur.advance(2);
    const char* hex_start = cur.cur();
    while (!cur.eof() &&
           iguana::detail::hex_digit_value(
               static_cast<unsigned char>(cur.peek())) >= 0) {
      cur.advance();
    }
    if (cur.cur() == hex_start) {
      return cur.make_err(errc::invalid_hex_number,
                          "expected hex digits after 0x");
    }
    if (!cur.eof() && (cur.peek() == '.' || cur.peek() == 'p' ||
                       cur.peek() == 'P')) {
      return cur.make_err(errc::invalid_hex_number,
                          "fractional or exponent hex numbers are invalid");
    }
    return {};
  }
  bool has_int_digits = false;
  if (cur.peek() == '0') {
    cur.advance();
    has_int_digits = true;
    if (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
      return cur.make_err(errc::invalid_number,
                          "leading zeros are not allowed in JSON5 numbers");
    }
  }
  else if (cur.peek() >= '1' && cur.peek() <= '9') {
    has_int_digits = true;
    while (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
      cur.advance();
    }
  }

  if (!cur.eof() && cur.peek() == '.') {
    cur.advance();
    const char* frac_start = cur.cur();
    while (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
      cur.advance();
    }
    if (!has_int_digits && cur.cur() == frac_start) {
      return cur.make_err(errc::invalid_number, "invalid decimal literal");
    }
  }
  else if (!has_int_digits) {
    return cur.make_err(errc::invalid_number, "invalid JSON5 number");
  }

  if (!cur.eof() && (cur.peek() == 'e' || cur.peek() == 'E')) {
    cur.advance();
    if (!cur.eof() && (cur.peek() == '+' || cur.peek() == '-')) {
      cur.advance();
    }
    if (cur.eof() || cur.peek() < '0' || cur.peek() > '9') {
      return cur.make_err(errc::invalid_number,
                          "expected exponent digits in JSON5 number");
    }
    while (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
      cur.advance();
    }
  }
  return {};
}

template <integral_type T>
[[nodiscard]] inline expected<void, error> parse_json_int(
    codec::text_cursor& cur, T& val) noexcept {
  using U = std::remove_cvref_t<T>;
  const size_t start_off = cur.offset();
  const char* p = cur.cur();
  const char* const end = cur.end();
  if (p >= end) [[unlikely]] {
    return cur.make_err(errc::unexpected_eof, "expected JSON number");
  }

  bool neg = false;
  if (*p == '-') {
    if constexpr (!std::is_signed_v<U>) {
      return make_error(errc::invalid_number, start_off,
                        "negative sign not allowed for unsigned integer");
    }
    neg = true;
    ++p;
    if (p >= end) [[unlikely]] {
      cur.restore(p);
      return cur.make_err(errc::invalid_number, "expected digit after '-'");
    }
  }

  uint64_t limit = 0;
  if constexpr (std::is_signed_v<U>) {
    const uint64_t max_pos = static_cast<uint64_t>(std::numeric_limits<U>::max());
    limit = neg ? (max_pos + 1ull) : max_pos;
  }
  else {
    limit = static_cast<uint64_t>(std::numeric_limits<U>::max());
  }
  const uint64_t limit_div10 = limit / 10ull;
  const uint64_t limit_mod10 = limit % 10ull;

  uint64_t acc = 0;
  bool overflow = false;

  const unsigned char c0 = static_cast<unsigned char>(*p);
  if (c0 == '0') {
    ++p;
    if (p < end && static_cast<unsigned char>(*p) >= '0' &&
        static_cast<unsigned char>(*p) <= '9') [[unlikely]] {
      cur.restore(p);
      return cur.make_err(errc::invalid_number,
                          "leading zeros are not allowed in JSON numbers");
    }
  }
  else if (c0 >= '1' && c0 <= '9') [[likely]] {
    acc = static_cast<uint64_t>(c0 - '0');
    ++p;
    while (p < end) {
      const unsigned char d =
          static_cast<unsigned char>(static_cast<unsigned char>(*p) - '0');
      if (d > 9u) {
        break;
      }
      if (acc > limit_div10 ||
          (acc == limit_div10 && static_cast<uint64_t>(d) > limit_mod10))
          [[unlikely]] {
        overflow = true;
      }
      else {
        acc = acc * 10ull + static_cast<uint64_t>(d);
      }
      ++p;
    }
  }
  else {
    cur.restore(p);
    return cur.make_err(errc::invalid_number, "invalid JSON number");
  }

  if (p < end && (*p == '.' || *p == 'e' || *p == 'E')) [[unlikely]] {
    cur.restore(p);
    return cur.make_err(errc::invalid_number,
                        "fractional or exponent number not valid for integer");
  }
  if (overflow) [[unlikely]] {
    cur.restore(p);
    return make_error(errc::number_out_of_range, start_off,
                      "numeric value out of range");
  }

  cur.restore(p);
  if constexpr (std::is_signed_v<U>) {
    if (neg) {
      val = static_cast<U>(static_cast<int64_t>(uint64_t{0} - acc));
    }
    else {
      val = static_cast<U>(acc);
    }
  }
  else {
    val = static_cast<U>(acc);
  }
  return {};
}

template <bool IsJson5, arithmetic_type T>
[[nodiscard]] inline expected<void, error> parse_json_number_ex(
    codec::text_cursor& cur, T& val) noexcept {
  const size_t start_off = cur.offset();
  if constexpr (!IsJson5) {
    if constexpr (integral_type<T>) {
      return parse_json_int(cur, val);
    }
    else {
      auto tok = scan_json_number_token(cur);
      if (!tok) {
        return unexpected<error>(std::move(tok).error());
      }
      return iguana::detail::from_chars_exact(*tok, val, start_off);
    }
  }
  else {
    bool neg = false;
    if (cur.peek() == '+') {
      cur.advance();
    }
    else if (cur.peek() == '-') {
      neg = true;
      cur.advance();
    }
    if (cur.eof()) {
      return make_error(errc::invalid_number, start_off,
                        "expected number after sign");
    }
    if (cur.consume("NaN")) {
      if constexpr (floating_type<T>) {
        val = neg ? -std::numeric_limits<T>::quiet_NaN()
                  : std::numeric_limits<T>::quiet_NaN();
        return {};
      }
      else {
        return make_error(errc::invalid_number, start_off,
                          "NaN is not valid for integer type");
      }
    }
    if (cur.consume("Infinity")) {
      if constexpr (floating_type<T>) {
        val = neg ? -std::numeric_limits<T>::infinity()
                  : std::numeric_limits<T>::infinity();
        return {};
      }
      else {
        return make_error(errc::invalid_number, start_off,
                          "Infinity is not valid for integer type");
      }
    }
    if (cur.peek() == '0' && (cur.peek(1) == 'x' || cur.peek(1) == 'X')) {
      cur.advance(2);
      const char* hex_start = cur.cur();
      while (!cur.eof() &&
             iguana::detail::hex_digit_value(
                 static_cast<unsigned char>(cur.peek())) >= 0) {
        cur.advance();
      }
      const char* hex_end = cur.cur();
      if (hex_start == hex_end) {
        return make_error(errc::invalid_hex_number, start_off,
                          "expected hex digits after 0x");
      }
      if (!cur.eof() && (cur.peek() == '.' || cur.peek() == 'p' ||
                         cur.peek() == 'P')) {
        return make_error(errc::invalid_hex_number, cur.offset(),
                          "fractional or exponent hex numbers are invalid");
      }
      if constexpr (integral_type<T>) {
        uint64_t uval = 0;
        auto [ptr, ec] = std::from_chars(hex_start, hex_end, uval, 16);
        if (ec == std::errc::result_out_of_range || ptr != hex_end) {
          return make_error(errc::number_out_of_range, start_off,
                            "hex integer out of range");
        }
        using U = std::remove_cvref_t<T>;
        if (neg) {
          if (uval == 0) {
            val = static_cast<U>(0);
            return {};
          }
          if constexpr (std::is_unsigned_v<U>) {
            return make_error(errc::number_out_of_range, start_off,
                              "negative hex integer for unsigned type");
          }
          else {
            constexpr uint64_t abs_min =
                static_cast<uint64_t>(std::numeric_limits<U>::max()) + 1ULL;
            if (uval > abs_min) {
              return make_error(errc::number_out_of_range, start_off,
                                "negative hex integer out of range");
            }
            val = static_cast<U>(~uval + 1ULL);
            return {};
          }
        }
        else {
          if (uval > static_cast<uint64_t>(std::numeric_limits<U>::max())) {
            return make_error(errc::number_out_of_range, start_off,
                              "hex integer out of range");
          }
          val = static_cast<U>(uval);
          return {};
        }
      }
      else {
        uint64_t uval = 0;
        auto [ptr, ec] = std::from_chars(hex_start, hex_end, uval, 16);
        if (ec == std::errc{}) {
          const auto d = static_cast<double>(uval);
          val = static_cast<T>(neg ? -d : d);
          return {};
        }
        double acc = 0.0;
        for (const char* p = hex_start; p < hex_end; ++p) {
          acc = acc * 16.0 +
                static_cast<double>(iguana::detail::hex_digit_value(
                    static_cast<unsigned char>(*p)));
        }
        val = static_cast<T>(neg ? -acc : acc);
        return {};
      }
    }

    // Decimal JSON5 number: backtrack to start_off, skip '+' if present, keep '-'
    cur.restore(cur.begin() + start_off);
    if (cur.peek() == '+') {
      cur.advance();
    }
    const char* parse_start = cur.cur();
    if (cur.peek() == '-') {
      cur.advance();
    }
    bool has_int = false;
    if (cur.peek() == '0') {
      cur.advance();
      has_int = true;
      if (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
        return make_error(errc::invalid_number, start_off,
                          "leading zeros are not allowed in JSON5 numbers");
      }
    }
    else if (cur.peek() >= '1' && cur.peek() <= '9') {
      has_int = true;
      while (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
        cur.advance();
      }
    }
    if (!cur.eof() && cur.peek() == '.') {
      cur.advance();
      const char* frac_start = cur.cur();
      while (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
        cur.advance();
      }
      if (!has_int && cur.cur() == frac_start) {
        return make_error(errc::invalid_number, start_off,
                          "invalid decimal literal");
      }
    }
    else if (!has_int) {
      return make_error(errc::invalid_number, start_off,
                        "invalid JSON5 number");
    }
    if (!cur.eof() && (cur.peek() == 'e' || cur.peek() == 'E')) {
      cur.advance();
      if (!cur.eof() && (cur.peek() == '+' || cur.peek() == '-')) {
        cur.advance();
      }
      if (cur.eof() || cur.peek() < '0' || cur.peek() > '9') {
        return make_error(errc::invalid_number, start_off,
                          "expected exponent digits");
      }
      while (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
        cur.advance();
      }
    }
    const std::string_view num_sv(
        parse_start, static_cast<size_t>(cur.cur() - parse_start));
    return iguana::detail::from_chars_exact(num_sv, val, start_off);
  }
}

template <bool IsJson5 = false, typename Opts = read_options>
[[nodiscard]] inline expected<void, error> skip_json_value_impl(
    codec::text_cursor& cur, const Opts& opts, uint32_t depth,
    std::string& scratch) {
  auto allow_trailing = [&]() noexcept -> bool {
    if constexpr (IsJson5) {
      return true;
    }
    else {
      return opts.allow_trailing_commas;
    }
  };
  if (depth > opts.max_depth) [[unlikely]] {
    return cur.make_err(errc::max_depth_exceeded, "JSON nesting too deep");
  }
  error ws_err{};
  if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
    return unexpected<error>(ws_err);
  }
  if (cur.eof()) [[unlikely]] {
    return cur.make_err(errc::unexpected_eof, "unexpected end of JSON input");
  }

  const char ch = cur.peek();
  if (ch == '"' || (IsJson5 && ch == '\'')) {
    auto res = scan_json_string_ex<IsJson5>(cur, scratch);
    if (!res) {
      return unexpected<error>(std::move(res).error());
    }
    return {};
  }
  if (ch == '{') {
    cur.advance();
    if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
      return unexpected<error>(ws_err);
    }
    if (cur.consume('}')) {
      return {};
    }
    while (true) {
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (allow_trailing() && cur.consume('}')) {
        return {};
      }
      auto k = scan_json_key_ex<IsJson5>(cur, scratch);
      if (!k) {
        return unexpected<error>(std::move(k).error());
      }
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (!cur.consume(':')) [[unlikely]] {
        return cur.make_err(errc::expected_colon, "expected ':' after key");
      }
      if (auto v = skip_json_value_impl<IsJson5>(cur, opts, depth + 1, scratch);
          !v) {
        return v;
      }
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (cur.consume('}')) {
        return {};
      }
      if (!cur.consume(',')) [[unlikely]] {
        return cur.make_err(errc::expected_comma, "expected ',' or '}'");
      }
    }
  }
  if (ch == '[') {
    cur.advance();
    if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
      return unexpected<error>(ws_err);
    }
    if (cur.consume(']')) {
      return {};
    }
    while (true) {
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (allow_trailing() && cur.consume(']')) {
        return {};
      }
      if (auto v = skip_json_value_impl<IsJson5>(cur, opts, depth + 1, scratch);
          !v) {
        return v;
      }
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (cur.consume(']')) {
        return {};
      }
      if (!cur.consume(',')) [[unlikely]] {
        return cur.make_err(errc::expected_comma, "expected ',' or ']'");
      }
    }
  }
  if (ch == 't') {
    if (!cur.consume("true")) {
      return cur.make_err(errc::expected_boolean, "expected 'true'");
    }
    return {};
  }
  if (ch == 'f') {
    if (!cur.consume("false")) {
      return cur.make_err(errc::expected_boolean, "expected 'false'");
    }
    return {};
  }
  if (ch == 'n') {
    if (!cur.consume("null")) {
      return cur.make_err(errc::expected_null, "expected 'null'");
    }
    return {};
  }
  if constexpr (IsJson5) {
    if (ch == 'N' || ch == 'I' || ch == '+' || ch == '-' || ch == '.' ||
        (ch >= '0' && ch <= '9')) {
      return skip_json5_number<true>(cur);
    }
  }
  else {
    if (ch == '-' || (ch >= '0' && ch <= '9')) {
      auto num = scan_json_number_token(cur);
      if (!num) {
        return unexpected<error>(std::move(num).error());
      }
      return {};
    }
  }
  return cur.make_err(errc::type_mismatch, "unexpected token in JSON value");
}

template <bool IsJson5 = false, typename Opts = read_options>
[[nodiscard]] inline expected<void, error> skip_json_value_ex(
    codec::text_cursor& cur, const Opts& opts, uint32_t depth) {
  std::string scratch;
  return skip_json_value_impl<IsJson5>(cur, opts, depth, scratch);
}

[[nodiscard]] inline expected<void, error> skip_json_value(
    codec::text_cursor& cur, const read_options& opts, uint32_t depth) {
  return skip_json_value_ex<false>(cur, opts, depth);
}

template <bool IsJson5 = false, typename Format = format,
          typename Opts = read_options, typename T = int>
[[nodiscard]] expected<void, error> read_json_value_impl(
    codec::text_cursor& cur, T& val, const Opts& opts, uint32_t depth,
    std::string& key_scratch);

template <bool IsJson5 = false, typename Format = format,
          typename Opts = read_options, typename T = int>
[[nodiscard]] expected<void, error> read_json_value_ex(codec::text_cursor& cur,
                                                       T& val, const Opts& opts,
                                                       uint32_t depth);

template <typename K>
[[nodiscard]] inline expected<K, error> parse_json_map_key(
    std::string_view key_sv, size_t key_offset) {
  using U = std::remove_cvref_t<K>;
  if constexpr (string_type<U>) {
    return U(key_sv);
  }
  else if constexpr (string_view_type<U>) {
    return U(key_sv);
  }
  else if constexpr (arithmetic_type<U>) {
    U key_val{};
    auto res = iguana::detail::from_chars_exact(key_sv, key_val, key_offset);
    if (!res) {
      return unexpected<error>(std::move(res).error());
    }
    return key_val;
  }
  else if constexpr (enum_type<U>) {
    if (auto e = refl::name_to_enum<U>(key_sv)) {
      return *e;
    }
    std::underlying_type_t<U> raw{};
    auto res = iguana::detail::from_chars_exact(key_sv, raw, key_offset);
    if (!res) {
      return make_error(errc::invalid_argument, key_offset,
                        "unknown enum key in JSON map");
    }
    return static_cast<U>(raw);
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported JSON map key type");
    return make_error(errc::unsupported_type, key_offset,
                      "unsupported map key");
  }
}

template <bool IsJson5, typename Format, typename Opts, typename T>
[[nodiscard]] expected<void, error> read_json_value_impl(
    codec::text_cursor& cur, T& val, const Opts& opts, uint32_t depth,
    std::string& key_scratch) {
  auto allow_trailing = [&]() noexcept -> bool {
    if constexpr (IsJson5) {
      return true;
    }
    else {
      return opts.allow_trailing_commas;
    }
  };
  if (depth > opts.max_depth) [[unlikely]] {
    return cur.make_err(errc::max_depth_exceeded, "JSON nesting too deep");
  }
  error ws_err{};
  if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
    return unexpected<error>(ws_err);
  }
  if (cur.eof()) [[unlikely]] {
    return cur.make_err(errc::unexpected_eof, "unexpected end of JSON input");
  }

  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_reader<U, Format, codec::text_cursor, Opts>) {
    return codec::invoke_custom_reader<Format>(val, cur, opts);
  }
  else if constexpr (bool_type<U>) {
    if (cur.consume("true")) {
      val = true;
      return {};
    }
    if (cur.consume("false")) {
      val = false;
      return {};
    }
    return cur.make_err(errc::expected_boolean, "expected JSON boolean");
  }
  else if constexpr (std::same_as<U, char>) {
    auto s = scan_json_string_ex<IsJson5>(cur, key_scratch);
    if (!s) {
      return unexpected<error>(std::move(s).error());
    }
    if (s->first.size() != 1) {
      return cur.make_err(errc::type_mismatch,
                          "expected single-character string for char");
    }
    val = s->first[0];
    return {};
  }
  else if constexpr (arithmetic_type<U>) {
    return parse_json_number_ex<IsJson5>(cur, val);
  }
  else if constexpr (enum_type<U>) {
    if (cur.peek() == '"' || (IsJson5 && cur.peek() == '\'')) {
      const size_t start_off = cur.offset();
      auto s = scan_json_string_ex<IsJson5>(cur, key_scratch);
      if (!s) {
        return unexpected<error>(std::move(s).error());
      }
      auto e = refl::name_to_enum<U>(s->first);
      if (!e) {
        return make_error(errc::invalid_argument, start_off,
                          "unknown enum string value");
      }
      val = *e;
      return {};
    }
    std::underlying_type_t<U> raw{};
    auto res = read_json_value_impl<IsJson5, Format>(cur, raw, opts, depth,
                                                     key_scratch);
    if (!res) {
      return res;
    }
    val = static_cast<U>(raw);
    return {};
  }
  else if constexpr (string_type<U>) {
    auto s = scan_json_string_ex<IsJson5>(cur, key_scratch);
    if (!s) {
      return unexpected<error>(std::move(s).error());
    }
    val.assign(s->first);
    return {};
  }
  else if constexpr (string_view_type<U>) {
    const size_t start_off = cur.offset();
    auto s = scan_json_string_ex<IsJson5>(cur, key_scratch);
    if (!s) {
      return unexpected<error>(std::move(s).error());
    }
    if (s->second) {
      return make_error(
          errc::invalid_escape, start_off,
          "cannot deserialize escaped JSON string into std::string_view");
    }
    val = s->first;
    return {};
  }
  else if constexpr (optional_type<U>) {
    if (cur.consume("null")) {
      val.reset();
      return {};
    }
    if (!val.has_value()) {
      val.emplace();
    }
    return read_json_value_impl<IsJson5, Format>(cur, *val, opts, depth,
                                                key_scratch);
  }
  else if constexpr (unique_ptr_type<U>) {
    if (cur.consume("null")) {
      val.reset();
      return {};
    }
    if (!val) {
      val = std::make_unique<typename U::element_type>();
    }
    return read_json_value_impl<IsJson5, Format>(cur, *val, opts, depth,
                                                key_scratch);
  }
  else if constexpr (shared_ptr_type<U>) {
    if (cur.consume("null")) {
      val.reset();
      return {};
    }
    if (!val) {
      val = std::make_shared<typename U::element_type>();
    }
    return read_json_value_impl<IsJson5, Format>(cur, *val, opts, depth,
                                                key_scratch);
  }
  else if constexpr (variant_type<U>) {
    const char* saved = cur.save();
    constexpr size_t N = std::variant_size_v<U>;
    bool matched = false;
    error fatal_err{};
    auto is_fatal = [](errc c) noexcept {
      return c == errc::max_depth_exceeded || c == errc::invalid_comment ||
             c == errc::unescaped_control_char ||
             c == errc::invalid_unicode_escape;
    };
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto try_alt = [&](auto idx_c) -> bool {
        if (matched || fatal_err.code != errc::ok) {
          return true;
        }
        constexpr size_t I = decltype(idx_c)::value;
        using alt_t = std::variant_alternative_t<I, U>;
        cur.restore(saved);
        if constexpr (std::same_as<alt_t, std::monostate>) {
          if (cur.consume("null")) {
            val.template emplace<I>();
            matched = true;
            return true;
          }
          return false;
        }
        else {
          alt_t candidate{};
          auto r = read_json_value_impl<IsJson5, Format>(cur, candidate, opts,
                                                         depth, key_scratch);
          if (r.has_value()) {
            val.template emplace<I>(std::move(candidate));
            matched = true;
            return true;
          }
          if (is_fatal(r.error().code)) {
            fatal_err = std::move(r).error();
            return true;
          }
          return false;
        }
      };
      (try_alt(std::integral_constant<size_t, Is>{}) || ...);
    }(std::make_index_sequence<N>{});

    if (fatal_err.code != errc::ok) {
      return unexpected<error>(std::move(fatal_err));
    }
    if (!matched) {
      cur.restore(saved);
      return cur.make_err(errc::type_mismatch,
                          "no variant alternative matched JSON value");
    }
    return {};
  }
  else if constexpr (sequence_container<U>) {
    if (!cur.consume('[')) [[unlikely]] {
      return cur.make_err(errc::expected_array_open, "expected '['");
    }
    val.clear();
    if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
      return unexpected<error>(ws_err);
    }
    if (cur.consume(']')) {
      return {};
    }
    while (true) {
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (allow_trailing() && cur.consume(']')) {
        return {};
      }
      typename U::value_type item{};
      if (auto r = read_json_value_impl<IsJson5, Format>(cur, item, opts,
                                                         depth + 1, key_scratch);
          !r) {
        return r;
      }
      val.push_back(std::move(item));
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (cur.consume(']')) {
        return {};
      }
      if (!cur.consume(',')) [[unlikely]] {
        return cur.make_err(errc::expected_comma, "expected ',' or ']'");
      }
    }
  }
  else if constexpr (set_container<U>) {
    if (!cur.consume('[')) [[unlikely]] {
      return cur.make_err(errc::expected_array_open, "expected '['");
    }
    val.clear();
    if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
      return unexpected<error>(ws_err);
    }
    if (cur.consume(']')) {
      return {};
    }
    while (true) {
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (allow_trailing() && cur.consume(']')) {
        return {};
      }
      typename U::value_type item{};
      if (auto r = read_json_value_impl<IsJson5, Format>(cur, item, opts,
                                                         depth + 1, key_scratch);
          !r) {
        return r;
      }
      val.insert(std::move(item));
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (cur.consume(']')) {
        return {};
      }
      if (!cur.consume(',')) [[unlikely]] {
        return cur.make_err(errc::expected_comma, "expected ',' or ']'");
      }
    }
  }
  else if constexpr (fixed_array_type<U>) {
    if (!cur.consume('[')) [[unlikely]] {
      return cur.make_err(errc::expected_array_open, "expected '['");
    }
    if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
      return unexpected<error>(ws_err);
    }
    const size_t cap = std::size(val);
    size_t idx = 0;
    if (!cur.consume(']')) {
      while (true) {
        if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
          return unexpected<error>(ws_err);
        }
        if (allow_trailing() && cur.consume(']')) {
          break;
        }
        if (idx >= cap) [[unlikely]] {
          return cur.make_err(errc::type_mismatch,
                              "JSON array exceeds fixed array capacity");
        }
        if (auto r = read_json_value_impl<IsJson5, Format>(
                cur, val[idx], opts, depth + 1, key_scratch);
            !r) {
          return r;
        }
        ++idx;
        if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
          return unexpected<error>(ws_err);
        }
        if (cur.consume(']')) {
          break;
        }
        if (!cur.consume(',')) [[unlikely]] {
          return cur.make_err(errc::expected_comma, "expected ',' or ']'");
        }
      }
    }
    if (idx != cap) [[unlikely]] {
      return cur.make_err(errc::type_mismatch,
                          "JSON array size does not match fixed array size");
    }
    return {};
  }
  else if constexpr (map_container<U>) {
    if (!cur.consume('{')) [[unlikely]] {
      return cur.make_err(errc::expected_object_open, "expected '{'");
    }
    val.clear();
    if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
      return unexpected<error>(ws_err);
    }
    if (cur.consume('}')) {
      return {};
    }
    using key_t = typename U::key_type;
    using mapped_t = typename U::mapped_type;
    while (true) {
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (allow_trailing() && cur.consume('}')) {
        return {};
      }
      const size_t key_off = cur.offset();
      auto kscan = scan_json_key_ex<IsJson5>(cur, key_scratch);
      if (!kscan) {
        return unexpected<error>(std::move(kscan).error());
      }
      if constexpr (string_view_type<key_t>) {
        if (kscan->second) {
          return make_error(
              errc::invalid_escape, key_off,
              "cannot borrow escaped JSON key into std::string_view");
        }
      }
      auto parsed_key = parse_json_map_key<key_t>(kscan->first, key_off);
      if (!parsed_key) {
        return unexpected<error>(std::move(parsed_key).error());
      }
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (!cur.consume(':')) [[unlikely]] {
        return cur.make_err(errc::expected_colon, "expected ':' after map key");
      }
      mapped_t mapped{};
      if (auto vr = read_json_value_impl<IsJson5, Format>(
              cur, mapped, opts, depth + 1, key_scratch);
          !vr) {
        return vr;
      }
      val.insert_or_assign(std::move(*parsed_key), std::move(mapped));
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (cur.consume('}')) {
        return {};
      }
      if (!cur.consume(',')) [[unlikely]] {
        return cur.make_err(errc::expected_comma, "expected ',' or '}'");
      }
    }
  }
  else if constexpr (pair_type<U>) {
    if (!cur.consume('[')) [[unlikely]] {
      return cur.make_err(errc::expected_array_open, "expected '['");
    }
    if (auto r1 = read_json_value_impl<IsJson5, Format>(
            cur, val.first, opts, depth + 1, key_scratch);
        !r1) {
      return r1;
    }
    if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
      return unexpected<error>(ws_err);
    }
    if (!cur.consume(',')) [[unlikely]] {
      return cur.make_err(errc::expected_comma, "expected ',' in pair");
    }
    if (auto r2 = read_json_value_impl<IsJson5, Format>(
            cur, val.second, opts, depth + 1, key_scratch);
        !r2) {
      return r2;
    }
    if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
      return unexpected<error>(ws_err);
    }
    if (allow_trailing()) {
      (void)cur.consume(',');
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
    }
    if (!cur.consume(']')) [[unlikely]] {
      return cur.make_err(errc::expected_array_close, "expected ']'");
    }
    return {};
  }
  else if constexpr (tuple_type<U>) {
    if (!cur.consume('[')) [[unlikely]] {
      return cur.make_err(errc::expected_array_open, "expected '['");
    }
    constexpr size_t N = std::tuple_size_v<U>;
    if constexpr (N == 0) {
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (!cur.consume(']')) [[unlikely]] {
        return cur.make_err(errc::expected_array_close, "expected ']'");
      }
      return {};
    }
    else {
      expected<void, error> status{};
      [&]<size_t... Is>(std::index_sequence<Is...>) {
        auto step = [&](auto idx_c) -> bool {
          constexpr size_t I = decltype(idx_c)::value;
          if constexpr (I > 0) {
            if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
              status = unexpected<error>(ws_err);
              return false;
            }
            if (!cur.consume(',')) [[unlikely]] {
              status = cur.make_err(errc::expected_comma,
                                    "expected ',' between tuple elements");
              return false;
            }
          }
          auto r = read_json_value_impl<IsJson5, Format>(
              cur, std::get<I>(val), opts, depth + 1, key_scratch);
          if (!r) {
            status = std::move(r);
            return false;
          }
          return true;
        };
        (step(std::integral_constant<size_t, Is>{}) && ...);
      }(std::make_index_sequence<N>{});
      if (!status) {
        return status;
      }
      if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
        return unexpected<error>(ws_err);
      }
      if (allow_trailing()) {
        (void)cur.consume(',');
        if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
          return unexpected<error>(ws_err);
        }
      }
      if (!cur.consume(']')) [[unlikely]] {
        return cur.make_err(errc::expected_array_close, "expected ']'");
      }
      return {};
    }
  }
  else if constexpr (refl::reflectable<U>) {
    if (!cur.consume('{')) [[unlikely]] {
      return cur.make_err(errc::expected_object_open, "expected '{'");
    }
    if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
      return unexpected<error>(ws_err);
    }

    constexpr size_t N = refl::meta<U>::count;
    constexpr bool has_req = [&]<size_t... Is>(std::index_sequence<Is...>) {
      return (false || ... ||
              refl::meta<U>::template field_info<Is>::is_required);
    }(std::make_index_sequence<N>{});

    std::array<bool, (N > 0 ? N : 1)> seen{};
    [[maybe_unused]] const size_t obj_start_off = cur.offset();

    if (!cur.consume('}')) {
      size_t hint_idx = 0;
      while (true) {
        if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
          return unexpected<error>(ws_err);
        }
        if (allow_trailing() && cur.consume('}')) {
          break;
        }
        const size_t key_off = cur.offset();
        auto kscan = scan_json_key_ex<IsJson5>(cur, key_scratch);
        if (!kscan) [[unlikely]] {
          return unexpected<error>(std::move(kscan).error());
        }
        if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
          return unexpected<error>(ws_err);
        }
        if (!cur.consume(':')) [[unlikely]] {
          return cur.make_err(errc::expected_colon, "expected ':' after key");
        }

        if constexpr (N == 0) {
          if (!opts.allow_unknown_fields) {
            return make_error(errc::unknown_field, key_off,
                              "unknown field in JSON object");
          }
          if (auto sk = skip_json_value_impl<IsJson5>(cur, opts, depth + 1,
                                                      key_scratch);
              !sk) {
            return sk;
          }
        }
        else {
          auto dr = refl::dispatch_by_name_with_hint(
              val, kscan->first, hint_idx,
              [&](auto& field, auto info) -> expected<void, error> {
                if constexpr (has_req) {
                  seen[decltype(info)::index] = true;
                }
                return read_json_value_impl<IsJson5, Format>(
                    cur, field, opts, depth + 1, key_scratch);
              });
          if (!dr) [[unlikely]] {
            return unexpected<error>(std::move(dr).error());
          }
          if (!*dr) [[unlikely]] {
            if (!opts.allow_unknown_fields) {
              return make_error(errc::unknown_field, key_off,
                                "unknown field in JSON object");
            }
            if (auto sk = skip_json_value_impl<IsJson5>(cur, opts, depth + 1,
                                                        key_scratch);
                !sk) {
              return sk;
            }
          }
        }

        if (!skip_ws_fast<IsJson5>(cur, opts, ws_err)) [[unlikely]] {
          return unexpected<error>(ws_err);
        }
        if (cur.consume('}')) {
          break;
        }
        if (!cur.consume(',')) [[unlikely]] {
          return cur.make_err(errc::expected_comma, "expected ',' or '}'");
        }
      }
    }

    if constexpr (has_req) {
      expected<void, error> req_status{};
      [&]<size_t... Is>(std::index_sequence<Is...>) {
        auto chk = [&](auto idx_c) -> bool {
          constexpr size_t I = decltype(idx_c)::value;
          if constexpr (refl::meta<U>::template field_info<I>::is_required) {
            if (!seen[I]) {
              req_status = make_error(
                  errc::missing_required_field, obj_start_off,
                  refl::meta<U>::template field_info<I>::name);
              return false;
            }
          }
          return true;
        };
        (chk(std::integral_constant<size_t, Is>{}) && ...);
      }(std::make_index_sequence<N>{});
      if (!req_status) {
        return req_status;
      }
    }
    return {};
  }
  else {
    static_assert(sizeof(U) == 0, "type is not deserializable from JSON");
    return cur.make_err(errc::unsupported_type,
                        "type is not deserializable from JSON");
  }
}

template <bool IsJson5, typename Format, typename Opts, typename T>
[[nodiscard]] expected<void, error> read_json_value_ex(codec::text_cursor& cur,
                                                       T& val, const Opts& opts,
                                                       uint32_t depth) {
  std::string key_scratch;
  return read_json_value_impl<IsJson5, Format>(cur, val, opts, depth,
                                               key_scratch);
}

template <typename T>
[[nodiscard]] expected<void, error> read_json_value(codec::text_cursor& cur,
                                                    T& val,
                                                    const read_options& opts,
                                                    uint32_t depth) {
  return read_json_value_ex<false, format>(cur, val, opts, depth);
}

}  // namespace iguana::json::detail
