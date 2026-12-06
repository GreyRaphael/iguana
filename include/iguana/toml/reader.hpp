#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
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
#include <vector>

#include "iguana/codec/codec.hpp"
#include "iguana/codec/cursor.hpp"
#include "iguana/core/charconv.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/core/utf8.hpp"
#include "iguana/toml/datetime.hpp"
#include "iguana/toml/options.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"

namespace iguana::toml::detail {

struct toml_string {
  std::string_view slice{};
  std::string owned{};
  size_t offset{0};
  bool has_owned{false};

  [[nodiscard]] std::string_view str() const noexcept {
    return has_owned ? std::string_view(owned) : slice;
  }
};

struct toml_int {
  uint64_t magnitude{0};
  bool is_negative{false};
};

struct toml_float {
  enum class kind_t : uint8_t { finite, pos_inf, neg_inf, nan };
  kind_t kind{kind_t::finite};
  std::string_view slice{};
  std::string owned{};
  bool has_owned{false};

  [[nodiscard]] std::string_view str() const noexcept {
    return has_owned ? std::string_view(owned) : slice;
  }
};

enum class table_origin : uint8_t {
  root,
  explicit_header,
  implicit_super,
  dotted_key,
  inline_table,
  aot_elem,
};

struct toml_node;
struct toml_entry;

struct toml_array {
  bool is_aot{false};
  std::vector<toml_node> elements;

  toml_array();
  ~toml_array();
  toml_array(const toml_array&);
  toml_array(toml_array&&);
  toml_array& operator=(const toml_array&);
  toml_array& operator=(toml_array&&);
};

struct toml_table {
  table_origin origin{table_origin::root};
  std::vector<toml_entry> entries;

  toml_table();
  explicit toml_table(table_origin o);
  ~toml_table();
  toml_table(const toml_table&);
  toml_table(toml_table&&);
  toml_table& operator=(const toml_table&);
  toml_table& operator=(toml_table&&);

  [[nodiscard]] toml_node* find(std::string_view key) noexcept;
  [[nodiscard]] const toml_node* find(std::string_view key) const noexcept;
};

struct toml_node {
  size_t offset{0};
  size_t raw_len{0};
  std::variant<toml_string, toml_int, toml_float, bool, date, time,
               local_datetime, offset_datetime, toml_array, toml_table>
      value;

  toml_node();
  ~toml_node();
  toml_node(const toml_node&);
  toml_node(toml_node&&);
  toml_node& operator=(const toml_node&);
  toml_node& operator=(toml_node&&);
};

struct toml_entry {
  toml_string key{};
  toml_node value{};
};

inline toml_array::toml_array() = default;
inline toml_array::~toml_array() = default;
inline toml_array::toml_array(const toml_array&) = default;
inline toml_array::toml_array(toml_array&&) = default;
inline toml_array& toml_array::operator=(const toml_array&) = default;
inline toml_array& toml_array::operator=(toml_array&&) = default;

inline toml_table::toml_table() = default;
inline toml_table::toml_table(table_origin o) : origin(o) {}
inline toml_table::~toml_table() = default;
inline toml_table::toml_table(const toml_table&) = default;
inline toml_table::toml_table(toml_table&&) = default;
inline toml_table& toml_table::operator=(const toml_table&) = default;
inline toml_table& toml_table::operator=(toml_table&&) = default;

inline toml_node::toml_node() = default;
inline toml_node::~toml_node() = default;
inline toml_node::toml_node(const toml_node&) = default;
inline toml_node::toml_node(toml_node&&) = default;
inline toml_node& toml_node::operator=(const toml_node&) = default;
inline toml_node& toml_node::operator=(toml_node&&) = default;

inline toml_node* toml_table::find(std::string_view key) noexcept {
  for (auto& e : entries) {
    if (e.key.str() == key) {
      return &e.value;
    }
  }
  return nullptr;
}

inline const toml_node* toml_table::find(std::string_view key) const noexcept {
  for (const auto& e : entries) {
    if (e.key.str() == key) {
      return &e.value;
    }
  }
  return nullptr;
}

[[nodiscard]] inline size_t find_invalid_utf8_offset(
    std::string_view sv) noexcept {
  size_t i = 0;
  const size_t n = sv.size();
  while (i < n) {
    const unsigned char b0 = static_cast<unsigned char>(sv[i]);
    if (b0 <= 0x7Fu) {
      ++i;
      continue;
    }
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
      if (i + 1 >= n || (static_cast<unsigned char>(sv[i + 1]) & 0xC0u) != 0x80u) {
        return i;
      }
      i += 2;
      continue;
    }
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
      if (i + 2 >= n) {
        return i;
      }
      const unsigned char b1 = static_cast<unsigned char>(sv[i + 1]);
      const unsigned char b2 = static_cast<unsigned char>(sv[i + 2]);
      if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u ||
          (b0 == 0xE0u && b1 < 0xA0u) || (b0 == 0xEDu && b1 >= 0xA0u)) {
        return i;
      }
      i += 3;
      continue;
    }
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
      if (i + 3 >= n) {
        return i;
      }
      const unsigned char b1 = static_cast<unsigned char>(sv[i + 1]);
      const unsigned char b2 = static_cast<unsigned char>(sv[i + 2]);
      const unsigned char b3 = static_cast<unsigned char>(sv[i + 3]);
      if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u ||
          (b3 & 0xC0u) != 0x80u || (b0 == 0xF0u && b1 < 0x90u) ||
          (b0 == 0xF4u && b1 > 0x8Fu)) {
        return i;
      }
      i += 4;
      continue;
    }
    return i;
  }
  return n;
}

[[nodiscard]] constexpr bool is_bare_key_char(char ch) noexcept {
  return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
         (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
}

[[nodiscard]] constexpr bool is_forbidden_ctrl(unsigned char c) noexcept {
  return (c < 0x20u && c != '\t') || c == 0x7Fu;
}

inline void skip_hspace(codec::text_cursor& cur) noexcept {
  while (!cur.eof() && (cur.peek() == ' ' || cur.peek() == '\t')) {
    cur.advance();
  }
}

[[nodiscard]] inline expected<void, error> skip_comment(
    codec::text_cursor& cur) noexcept {
  cur.advance();  // '#'
  while (!cur.eof()) {
    const unsigned char c = static_cast<unsigned char>(cur.peek());
    if (c == '\n' || c == '\r') {
      break;
    }
    if (is_forbidden_ctrl(c)) {
      return cur.make_err(errc::unescaped_control_char,
                          "control character in TOML comment");
    }
    cur.advance();
  }
  return {};
}

[[nodiscard]] inline expected<void, error> consume_eol(
    codec::text_cursor& cur) noexcept {
  if (cur.peek() == '\n') {
    cur.advance();
    return {};
  }
  if (cur.peek() == '\r') {
    if (cur.peek(1) != '\n') {
      return cur.make_err(errc::unescaped_control_char,
                          "bare CR is not allowed in TOML");
    }
    cur.advance(2);
    return {};
  }
  return cur.make_err(errc::trailing_characters, "expected newline in TOML");
}

[[nodiscard]] inline expected<void, error> skip_ws_comments_newlines(
    codec::text_cursor& cur) noexcept {
  while (!cur.eof()) {
    const char c = cur.peek();
    if (c == ' ' || c == '\t' || c == '\n') {
      cur.advance();
      continue;
    }
    if (c == '\r') {
      if (auto r = consume_eol(cur); !r) {
        return r;
      }
      continue;
    }
    if (c == '#') {
      if (auto r = skip_comment(cur); !r) {
        return r;
      }
      continue;
    }
    break;
  }
  return {};
}

[[nodiscard]] inline expected<void, error> consume_statement_end(
    codec::text_cursor& cur) noexcept {
  skip_hspace(cur);
  if (cur.peek() == '#') {
    if (auto r = skip_comment(cur); !r) {
      return r;
    }
  }
  if (cur.eof()) {
    return {};
  }
  if (cur.peek() == '\n' || cur.peek() == '\r') {
    return consume_eol(cur);
  }
  return cur.make_err(errc::trailing_characters,
                      "unexpected trailing characters on TOML line");
}

[[nodiscard]] inline expected<void, error> decode_toml_unicode_escape(
    codec::text_cursor& cur, size_t digits, std::string& out) {
  if (cur.remaining() < digits) {
    return cur.make_err(errc::invalid_unicode_escape,
                        "incomplete unicode escape in TOML string");
  }
  uint32_t cp = 0;
  for (size_t i = 0; i < digits; ++i) {
    const int d =
        iguana::detail::hex_digit_value(static_cast<unsigned char>(cur.peek()));
    if (d < 0) {
      return cur.make_err(errc::invalid_unicode_escape,
                          "invalid hex digit in TOML unicode escape");
    }
    cp = (cp << 4) | static_cast<uint32_t>(d);
    cur.advance();
  }
  char buf[4];
  const size_t n = iguana::detail::encode_utf8(cp, buf);
  if (n == 0) {
    return cur.make_err(errc::invalid_unicode_escape,
                        "invalid unicode scalar value in TOML escape");
  }
  out.append(buf, n);
  return {};
}

[[nodiscard]] inline expected<void, error> parse_toml_basic_string(
    codec::text_cursor& cur, toml_string& out, bool allow_multiline) {
  out = {};
  out.offset = cur.offset();
  if (!cur.consume('"')) {
    return cur.make_err(errc::expected_quote, "expected '\"'");
  }
  const bool is_multi = cur.peek(0) == '"' && cur.peek(1) == '"';
  if (is_multi) {
    if (!allow_multiline) {
      return make_error(errc::invalid_key, out.offset,
                        "multiline basic strings cannot be TOML keys");
    }
    cur.advance(2);
    if (cur.peek() == '\n') {
      cur.advance();
    }
    else if (cur.peek() == '\r' && cur.peek(1) == '\n') {
      cur.advance(2);
    }

    const char* run_start = cur.cur();
    auto materialize = [&]() {
      if (!out.has_owned) {
        out.owned.assign(cur.view_from(run_start));
        out.has_owned = true;
      }
      else {
        out.owned.append(cur.view_from(run_start));
      }
    };

    while (!cur.eof()) {
      const unsigned char c = static_cast<unsigned char>(cur.peek());
      if (c == '"') {
        size_t qcount = 0;
        while (cur.peek(qcount) == '"') {
          ++qcount;
        }
        if (qcount < 3u) {
          cur.advance(qcount);
          continue;
        }
        if (qcount > 5u) {
          return cur.make_err(
              errc::unterminated_quote,
              "too many consecutive quotes in multiline basic string");
        }
        const size_t extra = qcount - 3u;
        if (out.has_owned) {
          out.owned.append(cur.view_from(run_start));
          out.owned.append(extra, '"');
        }
        else if (extra > 0) {
          out.owned.assign(cur.view_from(run_start));
          out.owned.append(extra, '"');
          out.has_owned = true;
        }
        else {
          out.slice = cur.view_from(run_start);
        }
        cur.advance(qcount);
        return {};
      }
      if (c == '\\') {
        materialize();
        cur.advance();
        if (cur.eof()) {
          return cur.make_err(errc::unterminated_quote,
                              "unterminated escape in multiline string");
        }
        const char esc = cur.peek();
        if (esc == ' ' || esc == '\t' || esc == '\r' || esc == '\n') {
          while (!cur.eof() && (cur.peek() == ' ' || cur.peek() == '\t')) {
            cur.advance();
          }
          if (cur.eof() || (cur.peek() != '\r' && cur.peek() != '\n')) {
            return cur.make_err(errc::invalid_escape,
                                "invalid line-ending backslash escape");
          }
          while (!cur.eof()) {
            const char wc = cur.peek();
            if (wc == ' ' || wc == '\t' || wc == '\n') {
              cur.advance();
            }
            else if (wc == '\r') {
              if (cur.peek(1) != '\n') {
                return cur.make_err(errc::unescaped_control_char,
                                    "bare CR in multiline string");
              }
              cur.advance(2);
            }
            else {
              break;
            }
          }
          run_start = cur.cur();
          continue;
        }
        cur.advance();
        switch (esc) {
          case '"':
            out.owned.push_back('"');
            break;
          case '\\':
            out.owned.push_back('\\');
            break;
          case 'b':
            out.owned.push_back('\b');
            break;
          case 'f':
            out.owned.push_back('\f');
            break;
          case 'n':
            out.owned.push_back('\n');
            break;
          case 'r':
            out.owned.push_back('\r');
            break;
          case 't':
            out.owned.push_back('\t');
            break;
          case 'u':
            if (auto r = decode_toml_unicode_escape(cur, 4, out.owned); !r) {
              return r;
            }
            break;
          case 'U':
            if (auto r = decode_toml_unicode_escape(cur, 8, out.owned); !r) {
              return r;
            }
            break;
          default:
            return cur.make_err(errc::invalid_escape,
                                "invalid escape sequence in TOML string");
        }
        run_start = cur.cur();
        continue;
      }
      if (c == '\r') {
        if (cur.peek(1) != '\n') {
          return cur.make_err(errc::unescaped_control_char,
                              "bare CR in multiline TOML string");
        }
        cur.advance(2);
        continue;
      }
      if (c != '\n' && is_forbidden_ctrl(c)) {
        return cur.make_err(errc::unescaped_control_char,
                            "unescaped control character in TOML string");
      }
      cur.advance();
    }
    return make_error(errc::unterminated_quote, out.offset,
                      "unterminated multiline basic TOML string");
  }

  const char* run_start = cur.cur();
  while (!cur.eof()) {
    const unsigned char c = static_cast<unsigned char>(cur.peek());
    if (c == '"') {
      if (out.has_owned) {
        out.owned.append(cur.view_from(run_start));
      }
      else {
        out.slice = cur.view_from(run_start);
      }
      cur.advance();
      return {};
    }
    if (c == '\\') {
      if (!out.has_owned) {
        out.owned.assign(cur.view_from(run_start));
        out.has_owned = true;
      }
      else {
        out.owned.append(cur.view_from(run_start));
      }
      cur.advance();
      if (cur.eof()) {
        return cur.make_err(errc::unterminated_quote,
                            "unterminated escape in TOML string");
      }
      const char esc = cur.peek();
      cur.advance();
      switch (esc) {
        case '"':
          out.owned.push_back('"');
          break;
        case '\\':
          out.owned.push_back('\\');
          break;
        case 'b':
          out.owned.push_back('\b');
          break;
        case 'f':
          out.owned.push_back('\f');
          break;
        case 'n':
          out.owned.push_back('\n');
          break;
        case 'r':
          out.owned.push_back('\r');
          break;
        case 't':
          out.owned.push_back('\t');
          break;
        case 'u':
          if (auto r = decode_toml_unicode_escape(cur, 4, out.owned); !r) {
            return r;
          }
          break;
        case 'U':
          if (auto r = decode_toml_unicode_escape(cur, 8, out.owned); !r) {
            return r;
          }
          break;
        default:
          return cur.make_err(errc::invalid_escape,
                              "invalid escape sequence in TOML string");
      }
      run_start = cur.cur();
      continue;
    }
    if (c == '\r' || c == '\n') {
      return cur.make_err(errc::unterminated_quote,
                          "unterminated single-line TOML string");
    }
    if (is_forbidden_ctrl(c)) {
      return cur.make_err(errc::unescaped_control_char,
                          "unescaped control character in TOML string");
    }
    cur.advance();
  }
  return make_error(errc::unterminated_quote, out.offset,
                    "unterminated basic TOML string");
}

[[nodiscard]] inline expected<void, error> parse_toml_literal_string(
    codec::text_cursor& cur, toml_string& out, bool allow_multiline) {
  out = {};
  out.offset = cur.offset();
  if (!cur.consume('\'')) {
    return cur.make_err(errc::expected_quote, "expected '\''");
  }
  const bool is_multi = cur.peek(0) == '\'' && cur.peek(1) == '\'';
  if (is_multi) {
    if (!allow_multiline) {
      return make_error(errc::invalid_key, out.offset,
                        "multiline literal strings cannot be TOML keys");
    }
    cur.advance(2);
    if (cur.peek() == '\n') {
      cur.advance();
    }
    else if (cur.peek() == '\r' && cur.peek(1) == '\n') {
      cur.advance(2);
    }
    const char* start = cur.cur();
    while (!cur.eof()) {
      const unsigned char c = static_cast<unsigned char>(cur.peek());
      if (c == '\'') {
        size_t qcount = 0;
        while (cur.peek(qcount) == '\'') {
          ++qcount;
        }
        if (qcount < 3u) {
          cur.advance(qcount);
          continue;
        }
        if (qcount > 5u) {
          return cur.make_err(
              errc::unterminated_quote,
              "too many consecutive quotes in multiline literal string");
        }
        const size_t extra = qcount - 3u;
        const std::string_view body = cur.view_from(start);
        if (out.has_owned || extra > 0) {
          out.owned.assign(body);
          out.owned.append(extra, '\'');
          out.has_owned = true;
        }
        else {
          out.slice = body;
        }
        cur.advance(qcount);
        return {};
      }
      if (c == '\r') {
        if (cur.peek(1) != '\n') {
          return cur.make_err(errc::unescaped_control_char,
                              "bare CR in multiline literal TOML string");
        }
        cur.advance(2);
        continue;
      }
      if (c != '\n' && is_forbidden_ctrl(c)) {
        return cur.make_err(errc::unescaped_control_char,
                            "unescaped control character in literal string");
      }
      cur.advance();
    }
    return make_error(errc::unterminated_quote, out.offset,
                      "unterminated multiline literal TOML string");
  }

  const char* start = cur.cur();
  while (!cur.eof()) {
    const unsigned char c = static_cast<unsigned char>(cur.peek());
    if (c == '\'') {
      out.slice = cur.view_from(start);
      cur.advance();
      return {};
    }
    if (c == '\r' || c == '\n') {
      return cur.make_err(errc::unterminated_quote,
                          "unterminated single-line literal TOML string");
    }
    if (is_forbidden_ctrl(c)) {
      return cur.make_err(errc::unescaped_control_char,
                          "unescaped control character in literal string");
    }
    cur.advance();
  }
  return make_error(errc::unterminated_quote, out.offset,
                    "unterminated literal TOML string");
}

[[nodiscard]] inline expected<void, error> parse_key_segment(
    codec::text_cursor& cur, toml_string& out) {
  if (cur.eof()) {
    return cur.make_err(errc::invalid_key, "expected TOML key");
  }
  if (cur.peek() == '"') {
    return parse_toml_basic_string(cur, out, false);
  }
  if (cur.peek() == '\'') {
    return parse_toml_literal_string(cur, out, false);
  }
  out = {};
  out.offset = cur.offset();
  const char* start = cur.cur();
  while (!cur.eof() && is_bare_key_char(cur.peek())) {
    cur.advance();
  }
  if (cur.cur() == start) {
    return cur.make_err(errc::invalid_key, "invalid or empty TOML key");
  }
  out.slice = cur.view_from(start);
  return {};
}

[[nodiscard]] inline expected<void, error> parse_dotted_key(
    codec::text_cursor& cur, std::vector<toml_string>& path) {
  path.clear();
  while (true) {
    toml_string seg;
    if (auto r = parse_key_segment(cur, seg); !r) {
      return r;
    }
    path.push_back(std::move(seg));
    skip_hspace(cur);
    if (!cur.consume('.')) {
      break;
    }
    skip_hspace(cur);
  }
  return {};
}

[[nodiscard]] inline int base_digit_val(char ch, uint64_t base) noexcept {
  if (base == 16u) {
    return iguana::detail::hex_digit_value(static_cast<unsigned char>(ch));
  }
  if (base == 8u) {
    return (ch >= '0' && ch <= '7') ? (ch - '0') : -1;
  }
  return (ch == '0' || ch == '1') ? (ch - '0') : -1;
}

[[nodiscard]] inline expected<void, error> parse_prefixed_int(
    codec::text_cursor& cur, uint64_t base, toml_node& node) {
  const size_t start_off = cur.offset();
  cur.advance(2);  // 0x / 0o / 0b
  if (cur.eof() || base_digit_val(cur.peek(), base) < 0) {
    return make_error(errc::invalid_number, start_off,
                      "expected digit after TOML integer base prefix");
  }
  uint64_t uval = 0;
  bool prev_underscore = false;
  while (!cur.eof()) {
    const char ch = cur.peek();
    if (ch == '_') {
      if (prev_underscore) {
        return cur.make_err(errc::invalid_number,
                            "consecutive underscores in TOML integer");
      }
      prev_underscore = true;
      cur.advance();
      continue;
    }
    const int d = base_digit_val(ch, base);
    if (d < 0) {
      break;
    }
    prev_underscore = false;
    const uint64_t ud = static_cast<uint64_t>(d);
    if (uval > (std::numeric_limits<uint64_t>::max() - ud) / base) {
      return make_error(errc::number_out_of_range, start_off,
                        "TOML prefixed integer out of range");
    }
    uval = uval * base + ud;
    cur.advance();
  }
  if (prev_underscore) {
    return cur.make_err(errc::invalid_number,
                        "trailing underscore in TOML integer");
  }
  if (!is_toml_value_delim(cur.peek())) {
    return cur.make_err(errc::invalid_number,
                        "unexpected trailing characters in TOML integer");
  }
  node.value = toml_int{uval, false};
  return {};
}

[[nodiscard]] inline expected<void, error> parse_toml_number_or_bool(
    codec::text_cursor& cur, toml_node& node) {
  const size_t start_off = cur.offset();

  if (cur.consume("true")) {
    if (!is_toml_value_delim(cur.peek())) {
      return make_error(errc::invalid_scalar, start_off,
                        "unexpected trailing characters after 'true'");
    }
    node.value = true;
    return {};
  }
  if (cur.consume("false")) {
    if (!is_toml_value_delim(cur.peek())) {
      return make_error(errc::invalid_scalar, start_off,
                        "unexpected trailing characters after 'false'");
    }
    node.value = false;
    return {};
  }

  // Special floats: inf, +inf, -inf, nan, +nan, -nan
  auto match_kw = [&](std::string_view kw) noexcept -> bool {
    if (cur.remaining() >= kw.size() &&
        std::string_view(cur.cur(), kw.size()) == kw &&
        is_toml_value_delim(cur.peek(kw.size()))) {
      cur.advance(kw.size());
      return true;
    }
    return false;
  };
  if (match_kw("inf") || match_kw("+inf")) {
    node.value = toml_float{toml_float::kind_t::pos_inf, {}, {}, false};
    return {};
  }
  if (match_kw("-inf")) {
    node.value = toml_float{toml_float::kind_t::neg_inf, {}, {}, false};
    return {};
  }
  if (match_kw("nan") || match_kw("+nan") || match_kw("-nan")) {
    node.value = toml_float{toml_float::kind_t::nan, {}, {}, false};
    return {};
  }

  // Prefixed integers (0x, 0o, 0b - signs forbidden)
  if (cur.peek(0) == '0' && cur.remaining() >= 2) {
    const char p = cur.peek(1);
    if (p == 'x') {
      return parse_prefixed_int(cur, 16u, node);
    }
    if (p == 'o') {
      return parse_prefixed_int(cur, 8u, node);
    }
    if (p == 'b') {
      return parse_prefixed_int(cur, 2u, node);
    }
  }

  // Datetime literals
  if (starts_like_datetime(cur)) {
    auto dt = parse_datetime_literal(cur);
    if (!dt) {
      return unexpected<error>(std::move(dt).error());
    }
    std::visit([&](auto&& v) { node.value = v; }, *dt);
    return {};
  }

  // Decimal integer or float
  bool neg = false;
  bool has_sign = false;
  if (cur.peek() == '+') {
    has_sign = true;
    cur.advance();
  }
  else if (cur.peek() == '-') {
    neg = true;
    has_sign = true;
    cur.advance();
  }
  if (cur.eof() || !is_ascii_digit(cur.peek())) {
    return make_error(errc::invalid_number, start_off, "invalid TOML value");
  }

  bool has_underscore = false;
  const char* num_start = cur.cur();
  if (cur.peek() == '0') {
    cur.advance();
    if (!cur.eof() && (is_ascii_digit(cur.peek()) || cur.peek() == '_')) {
      return make_error(errc::invalid_number, start_off,
                        "leading zeros are not allowed in TOML numbers");
    }
  }
  else {
    cur.advance();
    bool prev_us = false;
    while (!cur.eof()) {
      const char ch = cur.peek();
      if (ch == '_') {
        if (prev_us) {
          return cur.make_err(errc::invalid_number,
                              "consecutive underscores in TOML number");
        }
        prev_us = true;
        has_underscore = true;
        cur.advance();
      }
      else if (is_ascii_digit(ch)) {
        prev_us = false;
        cur.advance();
      }
      else {
        break;
      }
    }
    if (prev_us) {
      return cur.make_err(errc::invalid_number,
                          "trailing underscore in TOML number");
    }
  }

  bool is_float = false;
  auto scan_frac_or_exp_digits = [&](const char* ctx) -> expected<void, error> {
    if (cur.eof() || !is_ascii_digit(cur.peek())) {
      return cur.make_err(errc::invalid_number, ctx);
    }
    bool prev_us = false;
    while (!cur.eof()) {
      const char ch = cur.peek();
      if (ch == '_') {
        if (prev_us) {
          return cur.make_err(errc::invalid_number,
                              "consecutive underscores in TOML float");
        }
        prev_us = true;
        has_underscore = true;
        cur.advance();
      }
      else if (is_ascii_digit(ch)) {
        prev_us = false;
        cur.advance();
      }
      else {
        break;
      }
    }
    if (prev_us) {
      return cur.make_err(errc::invalid_number,
                          "trailing underscore in TOML float");
    }
    return {};
  };

  if (cur.consume('.')) {
    is_float = true;
    if (auto r = scan_frac_or_exp_digits(
            "expected digit after decimal point in TOML float");
        !r) {
      return r;
    }
  }
  if (cur.peek() == 'e' || cur.peek() == 'E') {
    is_float = true;
    cur.advance();
    if (cur.peek() == '+' || cur.peek() == '-') {
      cur.advance();
    }
    if (auto r = scan_frac_or_exp_digits(
            "expected exponent digits in TOML float");
        !r) {
      return r;
    }
  }

  if (!is_toml_value_delim(cur.peek())) {
    return cur.make_err(errc::invalid_number,
                        "unexpected trailing characters in TOML number");
  }

  if (is_float) {
    // Include '-' for negative floats; strip '+' if present for from_chars.
    const char* raw_beg = cur.begin() + start_off;
    if (has_sign && !neg) {
      raw_beg = num_start;
    }
    const std::string_view raw_sv(raw_beg,
                                  static_cast<size_t>(cur.cur() - raw_beg));
    toml_float flt;
    flt.kind = toml_float::kind_t::finite;
    if (!has_underscore) {
      flt.slice = raw_sv;
    }
    else {
      flt.owned.reserve(raw_sv.size());
      for (char ch : raw_sv) {
        if (ch != '_') {
          flt.owned.push_back(ch);
        }
      }
      flt.has_owned = true;
    }
    node.value = std::move(flt);
    return {};
  }

  const std::string_view mag_sv(num_start,
                                static_cast<size_t>(cur.cur() - num_start));
  uint64_t uval = 0;
  for (char ch : mag_sv) {
    if (ch == '_') {
      continue;
    }
    const uint64_t ud = static_cast<uint64_t>(ch - '0');
    if (uval > (std::numeric_limits<uint64_t>::max() - ud) / 10u) {
      return make_error(errc::number_out_of_range, start_off,
                        "TOML integer out of range");
    }
    uval = uval * 10u + ud;
  }
  node.value = toml_int{uval, (neg && uval != 0)};
  return {};
}

[[nodiscard]] inline expected<void, error> insert_dotted_key(
    toml_table& target, const std::vector<toml_string>& path, toml_node&& val,
    uint32_t current_depth, const read_options& opts) {
  if (path.empty()) {
    return make_error(errc::invalid_key, 0, "empty TOML key path");
  }
  if (current_depth + path.size() > opts.max_depth) {
    return make_error(errc::max_depth_exceeded, path.back().offset,
                      "maximum TOML nesting depth exceeded");
  }
  toml_table* tbl = &target;
  for (size_t i = 0; i + 1 < path.size(); ++i) {
    const auto& seg = path[i];
    toml_node* existing = tbl->find(seg.str());
    if (!existing) {
      toml_node sub;
      sub.offset = seg.offset;
      sub.value = toml_table(table_origin::dotted_key);
      tbl->entries.push_back(toml_entry{seg, std::move(sub)});
      tbl = &std::get<toml_table>(tbl->entries.back().value.value);
    }
    else if (auto* sub_tbl = std::get_if<toml_table>(&existing->value)) {
      if (sub_tbl->origin != table_origin::dotted_key) {
        return make_error(errc::table_redefinition, seg.offset,
                          "cannot redefine or append to non-dotted TOML table");
      }
      tbl = sub_tbl;
    }
    else {
      return make_error(errc::table_redefinition, seg.offset,
                        "key path conflicts with existing TOML value");
    }
  }

  const auto& leaf = path.back();
  if (tbl->find(leaf.str()) != nullptr) {
    return make_error(errc::duplicate_key, leaf.offset,
                      "duplicate key in TOML table");
  }
  tbl->entries.push_back(toml_entry{leaf, std::move(val)});
  return {};
}

[[nodiscard]] inline expected<void, error> parse_toml_value(
    codec::text_cursor& cur, toml_node& out, const read_options& opts,
    uint32_t depth);

[[nodiscard]] inline expected<void, error> parse_toml_array(
    codec::text_cursor& cur, toml_node& out, const read_options& opts,
    uint32_t depth) {
  if (depth > opts.max_depth) {
    return cur.make_err(errc::max_depth_exceeded,
                        "maximum TOML nesting depth exceeded");
  }
  cur.advance();  // '['
  toml_array arr;
  while (true) {
    if (auto r = skip_ws_comments_newlines(cur); !r) {
      return r;
    }
    if (cur.eof()) {
      return cur.make_err(errc::expected_array_close,
                          "unterminated TOML array");
    }
    if (cur.consume(']')) {
      out.value = std::move(arr);
      return {};
    }
    toml_node elem;
    if (auto r = parse_toml_value(cur, elem, opts, depth + 1); !r) {
      return r;
    }
    arr.elements.push_back(std::move(elem));
    if (auto r = skip_ws_comments_newlines(cur); !r) {
      return r;
    }
    if (cur.consume(']')) {
      out.value = std::move(arr);
      return {};
    }
    if (!cur.consume(',')) {
      return cur.make_err(errc::expected_comma,
                          "expected ',' or ']' in TOML array");
    }
  }
}

[[nodiscard]] inline expected<void, error> parse_toml_inline_table(
    codec::text_cursor& cur, toml_node& out, const read_options& opts,
    uint32_t depth) {
  if (depth > opts.max_depth) {
    return cur.make_err(errc::max_depth_exceeded,
                        "maximum TOML nesting depth exceeded");
  }
  cur.advance();  // '{'
  toml_table tbl(table_origin::inline_table);
  skip_hspace(cur);
  if (cur.consume('}')) {
    out.value = std::move(tbl);
    return {};
  }
  std::vector<toml_string> path;
  while (true) {
    skip_hspace(cur);
    if (cur.eof()) {
      return cur.make_err(errc::expected_object_close,
                          "unterminated TOML inline table");
    }
    if (cur.peek() == '\r' || cur.peek() == '\n') {
      return cur.make_err(errc::expected_object_close,
                          "newlines are not allowed in TOML v1.0 inline tables");
    }
    if (auto kr = parse_dotted_key(cur, path); !kr) {
      return kr;
    }
    skip_hspace(cur);
    if (!cur.consume('=')) {
      return cur.make_err(errc::expected_equals,
                          "expected '=' in TOML inline table");
    }
    skip_hspace(cur);
    toml_node val;
    if (auto vr = parse_toml_value(cur, val, opts, depth + 1); !vr) {
      return vr;
    }
    if (auto ir = insert_dotted_key(tbl, path, std::move(val), depth, opts);
        !ir) {
      return ir;
    }
    skip_hspace(cur);
    if (cur.consume('}')) {
      out.value = std::move(tbl);
      return {};
    }
    if (cur.peek() == '\r' || cur.peek() == '\n') {
      return cur.make_err(errc::expected_object_close,
                          "newlines are not allowed in TOML v1.0 inline tables");
    }
    if (!cur.consume(',')) {
      return cur.make_err(errc::expected_comma,
                          "expected ',' or '}' in TOML inline table");
    }
    // TOML v1.0 forbids trailing comma in inline table: check next token
    skip_hspace(cur);
    if (cur.peek() == '}') {
      return cur.make_err(
          errc::invalid_key,
          "trailing comma is not allowed in TOML v1.0 inline tables");
    }
  }
}

[[nodiscard]] inline expected<void, error> parse_toml_value(
    codec::text_cursor& cur, toml_node& out, const read_options& opts,
    uint32_t depth) {
  if (depth > opts.max_depth) {
    return cur.make_err(errc::max_depth_exceeded,
                        "maximum TOML nesting depth exceeded");
  }
  if (cur.eof()) {
    return cur.make_err(errc::unexpected_eof, "expected TOML value");
  }
  out.offset = cur.offset();
  const char ch = cur.peek();
  expected<void, error> res{};
  if (ch == '"') {
    toml_string s;
    res = parse_toml_basic_string(cur, s, true);
    if (res) {
      out.value = std::move(s);
    }
  }
  else if (ch == '\'') {
    toml_string s;
    res = parse_toml_literal_string(cur, s, true);
    if (res) {
      out.value = std::move(s);
    }
  }
  else if (ch == '[') {
    res = parse_toml_array(cur, out, opts, depth);
  }
  else if (ch == '{') {
    res = parse_toml_inline_table(cur, out, opts, depth);
  }
  else {
    res = parse_toml_number_or_bool(cur, out);
  }
  if (!res) {
    return res;
  }
  out.raw_len = cur.offset() - out.offset;
  return {};
}

[[nodiscard]] inline expected<std::pair<toml_table*, uint32_t>, error>
resolve_table_header(toml_table& root, const std::vector<toml_string>& path,
                     bool is_aot, size_t header_off,
                     const read_options& opts) {
  if (path.empty()) {
    return make_error(errc::invalid_table_header, header_off,
                      "empty TOML table header");
  }
  if (path.size() > opts.max_depth) {
    return make_error(errc::max_depth_exceeded, header_off,
                      "TOML table header exceeds max_depth");
  }
  toml_table* tbl = &root;
  for (size_t i = 0; i + 1 < path.size(); ++i) {
    const auto& seg = path[i];
    toml_node* existing = tbl->find(seg.str());
    if (!existing) {
      toml_node sub;
      sub.offset = seg.offset;
      sub.value = toml_table(table_origin::implicit_super);
      tbl->entries.push_back(toml_entry{seg, std::move(sub)});
      tbl = &std::get<toml_table>(tbl->entries.back().value.value);
    }
    else if (auto* sub_tbl = std::get_if<toml_table>(&existing->value)) {
      if (sub_tbl->origin == table_origin::inline_table) {
        return make_error(errc::table_redefinition, seg.offset,
                          "cannot modify TOML inline table via header");
      }
      tbl = sub_tbl;
    }
    else if (auto* arr = std::get_if<toml_array>(&existing->value)) {
      if (!arr->is_aot || arr->elements.empty()) {
        return make_error(errc::table_redefinition, seg.offset,
                          "cannot traverse non-AOT array in TOML header");
      }
      auto* last_tbl = std::get_if<toml_table>(&arr->elements.back().value);
      if (!last_tbl) {
        return make_error(errc::table_redefinition, seg.offset,
                          "invalid array of tables element");
      }
      tbl = last_tbl;
    }
    else {
      return make_error(errc::table_redefinition, seg.offset,
                        "TOML header conflicts with existing scalar");
    }
  }

  const auto& leaf = path.back();
  toml_node* existing = tbl->find(leaf.str());
  const uint32_t active_depth = static_cast<uint32_t>(path.size());

  if (is_aot) {
    if (!existing) {
      toml_array arr;
      arr.is_aot = true;
      toml_node elem;
      elem.offset = header_off;
      elem.value = toml_table(table_origin::aot_elem);
      arr.elements.push_back(std::move(elem));
      toml_node arr_node;
      arr_node.offset = header_off;
      arr_node.value = std::move(arr);
      tbl->entries.push_back(toml_entry{leaf, std::move(arr_node)});
      auto& inserted_arr = std::get<toml_array>(tbl->entries.back().value.value);
      return std::pair<toml_table*, uint32_t>{
          &std::get<toml_table>(inserted_arr.elements.back().value),
          active_depth};
    }
    auto* arr = std::get_if<toml_array>(&existing->value);
    if (!arr || !arr->is_aot) {
      return make_error(errc::table_redefinition, leaf.offset,
                        "cannot redefine TOML table or static array as [[array]]");
    }
    toml_node elem;
    elem.offset = header_off;
    elem.value = toml_table(table_origin::aot_elem);
    arr->elements.push_back(std::move(elem));
    return std::pair<toml_table*, uint32_t>{
        &std::get<toml_table>(arr->elements.back().value), active_depth};
  }

  if (!existing) {
    toml_node sub;
    sub.offset = header_off;
    sub.value = toml_table(table_origin::explicit_header);
    tbl->entries.push_back(toml_entry{leaf, std::move(sub)});
    return std::pair<toml_table*, uint32_t>{
        &std::get<toml_table>(tbl->entries.back().value.value), active_depth};
  }
  auto* sub_tbl = std::get_if<toml_table>(&existing->value);
  if (!sub_tbl || sub_tbl->origin != table_origin::implicit_super) {
    return make_error(errc::table_redefinition, leaf.offset,
                      "TOML table cannot be redefined");
  }
  sub_tbl->origin = table_origin::explicit_header;
  existing->offset = header_off;
  return std::pair<toml_table*, uint32_t>{sub_tbl, active_depth};
}

[[nodiscard]] inline expected<toml_node, error> parse_toml_document(
    std::string_view input, const read_options& opts) {
  const char* orig_begin = input.data();
  const char* cur_ptr = orig_begin;
  const char* orig_end = orig_begin + input.size();

  if (input.size() >= 3 && static_cast<unsigned char>(input[0]) == 0xEF &&
      static_cast<unsigned char>(input[1]) == 0xBB &&
      static_cast<unsigned char>(input[2]) == 0xBF) {
    cur_ptr += 3;
  }

  if (opts.validate_utf8) {
    const std::string_view payload(cur_ptr, static_cast<size_t>(orig_end - cur_ptr));
    if (!iguana::detail::is_valid_utf8(payload)) {
      const size_t bad_rel = find_invalid_utf8_offset(payload);
      return make_error(
          errc::invalid_utf8,
          static_cast<size_t>(cur_ptr - orig_begin) + bad_rel,
          "invalid UTF-8 sequence in TOML input");
    }
  }

  codec::text_cursor cur(orig_begin, cur_ptr, orig_end);
  toml_node root_node;
  root_node.offset = static_cast<size_t>(cur_ptr - orig_begin);
  root_node.raw_len = static_cast<size_t>(orig_end - cur_ptr);
  root_node.value = toml_table(table_origin::root);

  toml_table* active_table = &std::get<toml_table>(root_node.value);
  uint32_t active_depth = 0;
  std::vector<toml_string> path;

  while (true) {
    if (auto r = skip_ws_comments_newlines(cur); !r) {
      return unexpected<error>(std::move(r).error());
    }
    if (cur.eof()) {
      break;
    }

    if (cur.peek() == '[') {
      const size_t hdr_off = cur.offset();
      cur.advance();
      const bool is_aot = cur.consume('[');
      skip_hspace(cur);
      if (auto pr = parse_dotted_key(cur, path); !pr) {
        return unexpected<error>(std::move(pr).error());
      }
      skip_hspace(cur);
      if (is_aot) {
        if (!cur.consume("]]")) {
          return cur.make_err(errc::invalid_table_header,
                              "expected ']]' closing TOML array-of-tables");
        }
      }
      else {
        if (!cur.consume(']')) {
          return cur.make_err(errc::invalid_table_header,
                              "expected ']' closing TOML table header");
        }
      }
      if (auto er = consume_statement_end(cur); !er) {
        return unexpected<error>(std::move(er).error());
      }
      auto resolved = resolve_table_header(
          std::get<toml_table>(root_node.value), path, is_aot, hdr_off, opts);
      if (!resolved) {
        return unexpected<error>(std::move(resolved).error());
      }
      active_table = resolved->first;
      active_depth = resolved->second;
      continue;
    }

    if (auto kr = parse_dotted_key(cur, path); !kr) {
      return unexpected<error>(std::move(kr).error());
    }
    skip_hspace(cur);
    if (!cur.consume('=')) {
      return cur.make_err(errc::expected_equals, "expected '=' after TOML key");
    }
    skip_hspace(cur);
    toml_node val;
    if (auto vr = parse_toml_value(cur, val, opts, active_depth + 1); !vr) {
      return unexpected<error>(std::move(vr).error());
    }
    if (auto er = consume_statement_end(cur); !er) {
      return unexpected<error>(std::move(er).error());
    }
    if (auto ir = insert_dotted_key(*active_table, path, std::move(val),
                                    active_depth, opts);
        !ir) {
      return unexpected<error>(std::move(ir).error());
    }
  }

  return root_node;
}

[[nodiscard]] constexpr bool is_fatal_toml_variant_err(errc c) noexcept {
  return c == errc::max_depth_exceeded || c == errc::invalid_escape ||
         c == errc::invalid_unicode_escape || c == errc::invalid_utf8 ||
         c == errc::duplicate_key || c == errc::table_redefinition;
}

template <typename Int>
[[nodiscard]] inline expected<void, error> convert_toml_int(
    const toml_int& ti, size_t off, Int& out) noexcept {
  using U = std::remove_cvref_t<Int>;
  if (ti.is_negative) {
    if constexpr (std::is_unsigned_v<U>) {
      return make_error(errc::number_out_of_range, off,
                        "negative integer for unsigned TOML field");
    }
    else {
      constexpr uint64_t abs_min =
          static_cast<uint64_t>(std::numeric_limits<U>::max()) + 1ULL;
      if (ti.magnitude > abs_min) {
        return make_error(errc::number_out_of_range, off,
                          "negative TOML integer out of range");
      }
      out = static_cast<U>(~ti.magnitude + 1ULL);
      return {};
    }
  }
  if (ti.magnitude > static_cast<uint64_t>(std::numeric_limits<U>::max())) {
    return make_error(errc::number_out_of_range, off,
                      "TOML integer out of range");
  }
  out = static_cast<U>(ti.magnitude);
  return {};
}

template <typename K>
[[nodiscard]] inline expected<K, error> parse_toml_map_key(
    const toml_string& key_tok) {
  using U = std::remove_cvref_t<K>;
  const std::string_view sv = key_tok.str();
  if constexpr (string_type<U>) {
    return U(sv);
  }
  else if constexpr (string_view_type<U>) {
    if (key_tok.has_owned) {
      return make_error(errc::invalid_escape, key_tok.offset,
                        "cannot borrow escaped TOML key into std::string_view");
    }
    return U(sv);
  }
  else if constexpr (bool_type<U>) {
    if (sv == "true") {
      return true;
    }
    if (sv == "false") {
      return false;
    }
    return make_error(errc::expected_boolean, key_tok.offset,
                      "invalid boolean TOML map key");
  }
  else if constexpr (arithmetic_type<U>) {
    U key_val{};
    auto r = iguana::detail::from_chars_exact(sv, key_val, key_tok.offset);
    if (!r) {
      return unexpected<error>(std::move(r).error());
    }
    return key_val;
  }
  else if constexpr (enum_type<U>) {
    if (auto e = refl::name_to_enum<U>(sv)) {
      return *e;
    }
    std::underlying_type_t<U> raw{};
    auto r = iguana::detail::from_chars_exact(sv, raw, key_tok.offset);
    if (!r) {
      return make_error(errc::invalid_argument, key_tok.offset,
                        "unknown enum TOML map key");
    }
    return static_cast<U>(raw);
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported TOML map key type");
    return make_error(errc::unsupported_type, key_tok.offset,
                      "unsupported TOML map key");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> bind_toml_node(
    const char* doc_begin, const toml_node& node, T& val,
    const read_options& opts, uint32_t depth);

template <typename T>
[[nodiscard]] expected<void, error> bind_toml_node(
    const char* doc_begin, const toml_node& node, T& val,
    const read_options& opts, uint32_t depth) {
  if (depth > opts.max_depth) {
    return make_error(errc::max_depth_exceeded, node.offset,
                      "maximum TOML nesting depth exceeded");
  }

  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_reader<U, format, codec::text_cursor,
                                         read_options>) {
    codec::text_cursor sub_cur(doc_begin, doc_begin + node.offset,
                               doc_begin + node.offset + node.raw_len);
    return codec::invoke_custom_reader<format>(val, sub_cur, opts);
  }
  else if constexpr (toml_datetime_type<U>) {
    if (const auto* p = std::get_if<U>(&node.value)) {
      val = *p;
      return {};
    }
    return make_error(errc::type_mismatch, node.offset,
                      "TOML datetime type mismatch");
  }
  else if constexpr (std::same_as<U, std::nullptr_t>) {
    return make_error(errc::type_mismatch, node.offset,
                      "TOML does not support null values");
  }
  else if constexpr (bool_type<U>) {
    if (const auto* b = std::get_if<bool>(&node.value)) {
      val = *b;
      return {};
    }
    return make_error(errc::type_mismatch, node.offset,
                      "expected TOML boolean");
  }
  else if constexpr (std::same_as<U, char>) {
    const auto* s = std::get_if<toml_string>(&node.value);
    if (!s) {
      return make_error(errc::type_mismatch, node.offset,
                        "expected TOML string for char");
    }
    const std::string_view sv = s->str();
    if (sv.size() != 1u) {
      return make_error(errc::type_mismatch, node.offset,
                        "expected single-character TOML string for char");
    }
    val = sv[0];
    return {};
  }
  else if constexpr (integral_type<U>) {
    const auto* ti = std::get_if<toml_int>(&node.value);
    if (!ti) {
      return make_error(errc::type_mismatch, node.offset,
                        "expected TOML integer");
    }
    return convert_toml_int(*ti, node.offset, val);
  }
  else if constexpr (floating_type<U>) {
    const auto* tf = std::get_if<toml_float>(&node.value);
    if (!tf) {
      return make_error(errc::type_mismatch, node.offset,
                        "expected TOML float");
    }
    switch (tf->kind) {
      case toml_float::kind_t::pos_inf:
        val = std::numeric_limits<U>::infinity();
        return {};
      case toml_float::kind_t::neg_inf:
        val = -std::numeric_limits<U>::infinity();
        return {};
      case toml_float::kind_t::nan:
        val = std::numeric_limits<U>::quiet_NaN();
        return {};
      case toml_float::kind_t::finite:
        return iguana::detail::from_chars_exact(tf->str(), val, node.offset);
    }
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (const auto* s = std::get_if<toml_string>(&node.value)) {
      if (auto e = refl::name_to_enum<U>(s->str())) {
        val = *e;
        return {};
      }
      return make_error(errc::invalid_argument, node.offset,
                        "unknown enum value in TOML");
    }
    if (const auto* ti = std::get_if<toml_int>(&node.value)) {
      std::underlying_type_t<U> raw{};
      if (auto r = convert_toml_int(*ti, node.offset, raw); !r) {
        return r;
      }
      val = static_cast<U>(raw);
      return {};
    }
    return make_error(errc::type_mismatch, node.offset,
                      "expected TOML string or integer for enum");
  }
  else if constexpr (string_type<U>) {
    const auto* s = std::get_if<toml_string>(&node.value);
    if (!s) {
      return make_error(errc::type_mismatch, node.offset,
                        "expected TOML string");
    }
    val.assign(s->str());
    return {};
  }
  else if constexpr (string_view_type<U>) {
    const auto* s = std::get_if<toml_string>(&node.value);
    if (!s) {
      return make_error(errc::type_mismatch, node.offset,
                        "expected TOML string");
    }
    if (s->has_owned) {
      return make_error(
          errc::invalid_escape, node.offset,
          "cannot borrow escaped/multiline TOML string into std::string_view");
    }
    val = s->str();
    return {};
  }
  else if constexpr (optional_type<U>) {
    if (!val.has_value()) {
      val.emplace();
    }
    return bind_toml_node(doc_begin, node, *val, opts, depth);
  }
  else if constexpr (unique_ptr_type<U>) {
    if (!val) {
      val = std::make_unique<typename U::element_type>();
    }
    return bind_toml_node(doc_begin, node, *val, opts, depth);
  }
  else if constexpr (shared_ptr_type<U>) {
    if (!val) {
      val = std::make_shared<typename U::element_type>();
    }
    return bind_toml_node(doc_begin, node, *val, opts, depth);
  }
  else if constexpr (variant_type<U>) {
    constexpr size_t N = std::variant_size_v<U>;
    bool matched = false;
    error fatal_err{};
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto try_alt = [&](auto idx_c) -> bool {
        if (matched || fatal_err.code != errc::ok) {
          return true;
        }
        constexpr size_t I = decltype(idx_c)::value;
        using alt_t = std::variant_alternative_t<I, U>;
        if constexpr (std::same_as<alt_t, std::monostate>) {
          return false;
        }
        else {
          alt_t cand{};
          auto r = bind_toml_node(doc_begin, node, cand, opts, depth);
          if (r.has_value()) {
            val.template emplace<I>(std::move(cand));
            matched = true;
            return true;
          }
          if (is_fatal_toml_variant_err(r.error().code)) {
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
      return make_error(errc::type_mismatch, node.offset,
                        "no variant alternative matched TOML value");
    }
    return {};
  }
  else if constexpr (sequence_container<U> || set_container<U>) {
    const auto* arr = std::get_if<toml_array>(&node.value);
    if (!arr) {
      return make_error(errc::type_mismatch, node.offset,
                        "expected TOML array");
    }
    val.clear();
    for (const auto& elem : arr->elements) {
      if constexpr (std::same_as<U, std::vector<bool>>) {
        bool item{};
        if (auto r = bind_toml_node(doc_begin, elem, item, opts, depth + 1);
            !r) {
          return r;
        }
        val.push_back(item);
      }
      else {
        typename U::value_type item{};
        if (auto r = bind_toml_node(doc_begin, elem, item, opts, depth + 1);
            !r) {
          return r;
        }
        if constexpr (sequence_container<U>) {
          val.push_back(std::move(item));
        }
        else {
          val.insert(std::move(item));
        }
      }
    }
    return {};
  }
  else if constexpr (fixed_array_type<U>) {
    constexpr bool is_const_span = []() consteval {
      if constexpr (span_type<U>) {
        return std::is_const_v<typename U::element_type>;
      }
      else {
        return false;
      }
    }();
    if constexpr (is_const_span) {
      return make_error(errc::unsupported_type, node.offset,
                        "cannot deserialize into span of const elements");
    }
    else {
      const auto* arr = std::get_if<toml_array>(&node.value);
      if (!arr) {
        return make_error(errc::type_mismatch, node.offset,
                          "expected TOML array for fixed array");
      }
      const size_t cap = std::size(val);
      if (arr->elements.size() != cap) {
        return make_error(errc::type_mismatch, node.offset,
                          "TOML array length does not match fixed array size");
      }
      for (size_t i = 0; i < cap; ++i) {
        if (auto r = bind_toml_node(doc_begin, arr->elements[i], val[i], opts,
                                    depth + 1);
            !r) {
          return r;
        }
      }
      return {};
    }
  }
  else if constexpr (pair_type<U>) {
    const auto* arr = std::get_if<toml_array>(&node.value);
    if (!arr || arr->elements.size() != 2u) {
      return make_error(errc::type_mismatch, node.offset,
                        "expected 2-element TOML array for std::pair");
    }
    if (auto r = bind_toml_node(doc_begin, arr->elements[0], val.first, opts,
                                depth + 1);
        !r) {
      return r;
    }
    return bind_toml_node(doc_begin, arr->elements[1], val.second, opts,
                          depth + 1);
  }
  else if constexpr (tuple_type<U>) {
    const auto* arr = std::get_if<toml_array>(&node.value);
    constexpr size_t N = std::tuple_size_v<U>;
    if (!arr || arr->elements.size() != N) {
      return make_error(errc::type_mismatch, node.offset,
                        "TOML array length does not match std::tuple size");
    }
    expected<void, error> status{};
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto step = [&](auto idx_c) -> bool {
        constexpr size_t I = decltype(idx_c)::value;
        auto r = bind_toml_node(doc_begin, arr->elements[I], std::get<I>(val),
                                opts, depth + 1);
        if (!r) {
          status = std::move(r);
          return false;
        }
        return true;
      };
      (step(std::integral_constant<size_t, Is>{}) && ...);
    }(std::make_index_sequence<N>{});
    return status;
  }
  else if constexpr (map_container<U>) {
    const auto* tbl = std::get_if<toml_table>(&node.value);
    if (!tbl) {
      return make_error(errc::type_mismatch, node.offset,
                        "expected TOML table for map");
    }
    val.clear();
    using key_t = typename U::key_type;
    using mapped_t = typename U::mapped_type;
    for (const auto& entry : tbl->entries) {
      auto parsed_key = parse_toml_map_key<key_t>(entry.key);
      if (!parsed_key) {
        return unexpected<error>(std::move(parsed_key).error());
      }
      mapped_t mv{};
      if (auto vr = bind_toml_node(doc_begin, entry.value, mv, opts, depth + 1);
          !vr) {
        return vr;
      }
      val.insert_or_assign(std::move(*parsed_key), std::move(mv));
    }
    return {};
  }
  else if constexpr (refl::reflectable<U>) {
    const auto* tbl = std::get_if<toml_table>(&node.value);
    if (!tbl) {
      return make_error(errc::type_mismatch, node.offset,
                        "expected TOML table for struct");
    }
    constexpr size_t N = refl::meta<U>::count;
    constexpr bool has_req = [&]<size_t... Is>(std::index_sequence<Is...>) {
      return (false || ... ||
              refl::meta<U>::template field_info<Is>::is_required);
    }(std::make_index_sequence<N>{});
    std::array<bool, (N > 0 ? N : 1)> seen{};
    size_t hint_idx = 0;

    for (const auto& entry : tbl->entries) {
      if constexpr (N == 0) {
        if (!opts.allow_unknown_fields) {
          return make_error(errc::unknown_field, entry.key.offset,
                            "unknown field in TOML table");
        }
      }
      else {
        auto dr = refl::dispatch_by_name_with_hint(
            val, entry.key.str(), hint_idx,
            [&](auto& field, auto info) -> expected<void, error> {
              if constexpr (has_req) {
                seen[decltype(info)::index] = true;
              }
              return bind_toml_node(doc_begin, entry.value, field, opts,
                                    depth + 1);
            });
        if (!dr) {
          return unexpected<error>(std::move(dr).error());
        }
        if (!*dr && !opts.allow_unknown_fields) {
          return make_error(errc::unknown_field, entry.key.offset,
                            "unknown field in TOML table");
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
                  errc::missing_required_field, node.offset,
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
    static_assert(sizeof(U) == 0, "type is not deserializable from TOML");
    return make_error(errc::unsupported_type, node.offset,
                      "type is not deserializable from TOML");
  }
}

template <typename T>
[[nodiscard]] inline expected<void, error> read_toml_root(
    T& val, std::string_view input, const read_options& opts) {
  using U = std::remove_cvref_t<T>;
  if constexpr (codec::has_custom_reader<U, format, codec::text_cursor,
                                         read_options>) {
    const char* cur_ptr = input.data();
    if (input.size() >= 3 && static_cast<unsigned char>(input[0]) == 0xEF &&
        static_cast<unsigned char>(input[1]) == 0xBB &&
        static_cast<unsigned char>(input[2]) == 0xBF) {
      cur_ptr += 3;
    }
    if (opts.validate_utf8) {
      const std::string_view payload(
          cur_ptr, static_cast<size_t>((input.data() + input.size()) - cur_ptr));
      if (!iguana::detail::is_valid_utf8(payload)) {
        const size_t bad_rel = find_invalid_utf8_offset(payload);
        return make_error(
            errc::invalid_utf8,
            static_cast<size_t>(cur_ptr - input.data()) + bad_rel,
            "invalid UTF-8 sequence in TOML input");
      }
    }
    codec::text_cursor cur(input.data(), cur_ptr, input.data() + input.size());
    if (auto r = skip_ws_comments_newlines(cur); !r) {
      return r;
    }
    if (auto r = codec::invoke_custom_reader<format>(val, cur, opts); !r) {
      return r;
    }
    if (auto r = skip_ws_comments_newlines(cur); !r) {
      return r;
    }
    if (!cur.eof()) {
      return cur.make_err(errc::trailing_characters,
                          "trailing characters after TOML custom value");
    }
    return {};
  }
  else {
    auto doc = parse_toml_document(input, opts);
    if (!doc) {
      return unexpected<error>(std::move(doc).error());
    }
    return bind_toml_node(input.data(), *doc, val, opts, 0);
  }
}

}  // namespace iguana::toml::detail
