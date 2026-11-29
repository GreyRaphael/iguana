#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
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
#include "iguana/reflect/enum_reflect.hpp"
#include "iguana/reflect/meta.hpp"

namespace iguana::json::detail {

[[nodiscard]] inline expected<void, error> skip_ws_and_comments(
    codec::text_cursor& cur, const read_options& opts) noexcept {
  while (!cur.eof()) {
    const char c = cur.peek();
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      cur.advance();
      continue;
    }
    if (opts.allow_comments && c == '/') {
      const char next = cur.peek(1);
      if (next == '/') {
        cur.advance(2);
        while (!cur.eof() && cur.peek() != '\n') {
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

// Reads a JSON string literal. If it has no escapes, returns a zero-copy view
// over the input and leaves `scratch` untouched. Otherwise unescapes into
// `scratch` and returns a view into `scratch`.
[[nodiscard]] inline expected<std::pair<std::string_view, bool>, error>
scan_json_string(codec::text_cursor& cur, std::string& scratch) {
  if (!cur.consume('"')) {
    return cur.make_err(errc::expected_quote, "expected '\"' for JSON string");
  }
  const char* run_start = cur.cur();
  bool has_escapes = false;
  if (!scratch.empty()) {
    scratch.clear();
  }

  while (!cur.eof()) {
    const unsigned char c = static_cast<unsigned char>(cur.peek());
    if (c == '"') {
      const auto tail = cur.view_from(run_start);
      cur.advance();
      if (!has_escapes) {
        return std::pair<std::string_view, bool>{tail, false};
      }
      scratch.append(tail);
      return std::pair<std::string_view, bool>{scratch, true};
    }
    if (c < 0x20u) {
      return cur.make_err(errc::unescaped_control_char,
                          "unescaped control character in JSON string");
    }
    if (c == '\\') {
      has_escapes = true;
      scratch.append(cur.view_from(run_start));
      cur.advance();
      if (cur.eof()) {
        return cur.make_err(errc::invalid_escape,
                            "incomplete escape sequence in JSON string");
      }
      const char esc = cur.peek();
      cur.advance();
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
          return cur.make_err(errc::invalid_escape, "invalid JSON escape");
      }
      run_start = cur.cur();
      continue;
    }
    cur.advance();
  }
  return cur.make_err(errc::expected_quote, "unterminated JSON string");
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

[[nodiscard]] inline expected<void, error> skip_json_value(
    codec::text_cursor& cur, const read_options& opts, uint32_t depth) {
  if (depth > opts.max_depth) {
    return cur.make_err(errc::max_depth_exceeded, "JSON nesting too deep");
  }
  if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
    return ws;
  }
  if (cur.eof()) {
    return cur.make_err(errc::unexpected_eof, "unexpected end of JSON input");
  }

  const char ch = cur.peek();
  if (ch == '"') {
    std::string dummy;
    auto res = scan_json_string(cur, dummy);
    if (!res) {
      return unexpected<error>(std::move(res).error());
    }
    return {};
  }
  if (ch == '{') {
    cur.advance();
    if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
      return ws;
    }
    if (cur.consume('}')) {
      return {};
    }
    std::string dummy;
    while (true) {
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (opts.allow_trailing_commas && cur.consume('}')) {
        return {};
      }
      auto k = scan_json_string(cur, dummy);
      if (!k) {
        return unexpected<error>(std::move(k).error());
      }
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (!cur.consume(':')) {
        return cur.make_err(errc::expected_colon, "expected ':' after key");
      }
      if (auto v = skip_json_value(cur, opts, depth + 1); !v) {
        return v;
      }
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (cur.consume('}')) {
        return {};
      }
      if (!cur.consume(',')) {
        return cur.make_err(errc::expected_comma, "expected ',' or '}'");
      }
    }
  }
  if (ch == '[') {
    cur.advance();
    if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
      return ws;
    }
    if (cur.consume(']')) {
      return {};
    }
    while (true) {
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (opts.allow_trailing_commas && cur.consume(']')) {
        return {};
      }
      if (auto v = skip_json_value(cur, opts, depth + 1); !v) {
        return v;
      }
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (cur.consume(']')) {
        return {};
      }
      if (!cur.consume(',')) {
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
  if (ch == '-' || (ch >= '0' && ch <= '9')) {
    auto num = scan_json_number_token(cur);
    if (!num) {
      return unexpected<error>(std::move(num).error());
    }
    return {};
  }
  return cur.make_err(errc::type_mismatch, "unexpected token in JSON value");
}

template <typename T>
[[nodiscard]] expected<void, error> read_json_value(codec::text_cursor& cur,
                                                    T& val,
                                                    const read_options& opts,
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

template <typename T>
[[nodiscard]] expected<void, error> read_json_value(codec::text_cursor& cur,
                                                    T& val,
                                                    const read_options& opts,
                                                    uint32_t depth) {
  if (depth > opts.max_depth) {
    return cur.make_err(errc::max_depth_exceeded, "JSON nesting too deep");
  }
  if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
    return ws;
  }
  if (cur.eof()) {
    return cur.make_err(errc::unexpected_eof, "unexpected end of JSON input");
  }

  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_reader<U, format, codec::text_cursor,
                                         read_options>) {
    return codec::invoke_custom_reader<format>(val, cur, opts);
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
    std::string buf;
    auto s = scan_json_string(cur, buf);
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
    const size_t start_off = cur.offset();
    auto tok = scan_json_number_token(cur);
    if (!tok) {
      return unexpected<error>(std::move(tok).error());
    }
    return iguana::detail::from_chars_exact(*tok, val, start_off);
  }
  else if constexpr (enum_type<U>) {
    if (cur.peek() == '"') {
      const size_t start_off = cur.offset();
      std::string buf;
      auto s = scan_json_string(cur, buf);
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
    auto res = read_json_value(cur, raw, opts, depth);
    if (!res) {
      return res;
    }
    val = static_cast<U>(raw);
    return {};
  }
  else if constexpr (string_type<U>) {
    std::string buf;
    auto s = scan_json_string(cur, buf);
    if (!s) {
      return unexpected<error>(std::move(s).error());
    }
    if (s->second) {
      val = std::move(buf);
    }
    else {
      val.assign(s->first);
    }
    return {};
  }
  else if constexpr (string_view_type<U>) {
    const size_t start_off = cur.offset();
    std::string dummy;
    auto s = scan_json_string(cur, dummy);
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
    return read_json_value(cur, *val, opts, depth);
  }
  else if constexpr (unique_ptr_type<U>) {
    if (cur.consume("null")) {
      val.reset();
      return {};
    }
    if (!val) {
      val = std::make_unique<typename U::element_type>();
    }
    return read_json_value(cur, *val, opts, depth);
  }
  else if constexpr (shared_ptr_type<U>) {
    if (cur.consume("null")) {
      val.reset();
      return {};
    }
    if (!val) {
      val = std::make_shared<typename U::element_type>();
    }
    return read_json_value(cur, *val, opts, depth);
  }
  else if constexpr (variant_type<U>) {
    const char* saved = cur.save();
    constexpr size_t N = std::variant_size_v<U>;
    bool matched = false;
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto try_alt = [&](auto idx_c) -> bool {
        if (matched) {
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
          if (read_json_value(cur, candidate, opts, depth).has_value()) {
            val.template emplace<I>(std::move(candidate));
            matched = true;
            return true;
          }
          return false;
        }
      };
      (try_alt(std::integral_constant<size_t, Is>{}) || ...);
    }(std::make_index_sequence<N>{});

    if (!matched) {
      cur.restore(saved);
      return cur.make_err(errc::type_mismatch,
                          "no variant alternative matched JSON value");
    }
    return {};
  }
  else if constexpr (sequence_container<U>) {
    if (!cur.consume('[')) {
      return cur.make_err(errc::expected_array_open, "expected '['");
    }
    val.clear();
    if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
      return ws;
    }
    if (cur.consume(']')) {
      return {};
    }
    while (true) {
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (opts.allow_trailing_commas && cur.consume(']')) {
        return {};
      }
      typename U::value_type item{};
      if (auto r = read_json_value(cur, item, opts, depth + 1); !r) {
        return r;
      }
      val.push_back(std::move(item));
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (cur.consume(']')) {
        return {};
      }
      if (!cur.consume(',')) {
        return cur.make_err(errc::expected_comma, "expected ',' or ']'");
      }
    }
  }
  else if constexpr (set_container<U>) {
    if (!cur.consume('[')) {
      return cur.make_err(errc::expected_array_open, "expected '['");
    }
    val.clear();
    if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
      return ws;
    }
    if (cur.consume(']')) {
      return {};
    }
    while (true) {
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (opts.allow_trailing_commas && cur.consume(']')) {
        return {};
      }
      typename U::value_type item{};
      if (auto r = read_json_value(cur, item, opts, depth + 1); !r) {
        return r;
      }
      val.insert(std::move(item));
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (cur.consume(']')) {
        return {};
      }
      if (!cur.consume(',')) {
        return cur.make_err(errc::expected_comma, "expected ',' or ']'");
      }
    }
  }
  else if constexpr (fixed_array_type<U>) {
    if (!cur.consume('[')) {
      return cur.make_err(errc::expected_array_open, "expected '['");
    }
    if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
      return ws;
    }
    const size_t cap = std::size(val);
    size_t idx = 0;
    if (!cur.consume(']')) {
      while (true) {
        if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
          return ws;
        }
        if (opts.allow_trailing_commas && cur.consume(']')) {
          break;
        }
        if (idx >= cap) {
          return cur.make_err(errc::type_mismatch,
                              "JSON array exceeds fixed array capacity");
        }
        if (auto r = read_json_value(cur, val[idx], opts, depth + 1); !r) {
          return r;
        }
        ++idx;
        if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
          return ws;
        }
        if (cur.consume(']')) {
          break;
        }
        if (!cur.consume(',')) {
          return cur.make_err(errc::expected_comma, "expected ',' or ']'");
        }
      }
    }
    if (idx != cap) {
      return cur.make_err(errc::type_mismatch,
                          "JSON array size does not match fixed array size");
    }
    return {};
  }
  else if constexpr (map_container<U>) {
    if (!cur.consume('{')) {
      return cur.make_err(errc::expected_object_open, "expected '{'");
    }
    val.clear();
    if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
      return ws;
    }
    if (cur.consume('}')) {
      return {};
    }
    using key_t = typename U::key_type;
    using mapped_t = typename U::mapped_type;
    std::string key_scratch;
    while (true) {
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (opts.allow_trailing_commas && cur.consume('}')) {
        return {};
      }
      const size_t key_off = cur.offset();
      auto kscan = scan_json_string(cur, key_scratch);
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
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (!cur.consume(':')) {
        return cur.make_err(errc::expected_colon, "expected ':' after map key");
      }
      mapped_t mapped{};
      if (auto vr = read_json_value(cur, mapped, opts, depth + 1); !vr) {
        return vr;
      }
      val.insert_or_assign(std::move(*parsed_key), std::move(mapped));
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (cur.consume('}')) {
        return {};
      }
      if (!cur.consume(',')) {
        return cur.make_err(errc::expected_comma, "expected ',' or '}'");
      }
    }
  }
  else if constexpr (pair_type<U>) {
    if (!cur.consume('[')) {
      return cur.make_err(errc::expected_array_open, "expected '['");
    }
    if (auto r1 = read_json_value(cur, val.first, opts, depth + 1); !r1) {
      return r1;
    }
    if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
      return ws;
    }
    if (!cur.consume(',')) {
      return cur.make_err(errc::expected_comma, "expected ',' in pair");
    }
    if (auto r2 = read_json_value(cur, val.second, opts, depth + 1); !r2) {
      return r2;
    }
    if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
      return ws;
    }
    if (opts.allow_trailing_commas) {
      (void)cur.consume(',');
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
    }
    if (!cur.consume(']')) {
      return cur.make_err(errc::expected_array_close, "expected ']'");
    }
    return {};
  }
  else if constexpr (tuple_type<U>) {
    if (!cur.consume('[')) {
      return cur.make_err(errc::expected_array_open, "expected '['");
    }
    constexpr size_t N = std::tuple_size_v<U>;
    if constexpr (N == 0) {
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (!cur.consume(']')) {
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
            if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
              status = std::move(ws);
              return false;
            }
            if (!cur.consume(',')) {
              status = cur.make_err(errc::expected_comma,
                                    "expected ',' between tuple elements");
              return false;
            }
          }
          auto r = read_json_value(cur, std::get<I>(val), opts, depth + 1);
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
      if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
        return ws;
      }
      if (opts.allow_trailing_commas) {
        (void)cur.consume(',');
        if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
          return ws;
        }
      }
      if (!cur.consume(']')) {
        return cur.make_err(errc::expected_array_close, "expected ']'");
      }
      return {};
    }
  }
  else if constexpr (refl::reflectable<U>) {
    if (!cur.consume('{')) {
      return cur.make_err(errc::expected_object_open, "expected '{'");
    }
    if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
      return ws;
    }

    constexpr size_t N = refl::meta<U>::count;
    constexpr bool has_req = [&]<size_t... Is>(std::index_sequence<Is...>) {
      return (false || ... ||
              refl::meta<U>::template field_info<Is>::is_required);
    }(std::make_index_sequence<N>{});

    std::array<bool, (N > 0 ? N : 1)> seen{};
    const size_t obj_start_off = cur.offset();

    if (!cur.consume('}')) {
      std::string key_scratch;
      size_t hint_idx = 0;
      while (true) {
        if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
          return ws;
        }
        if (opts.allow_trailing_commas && cur.consume('}')) {
          break;
        }
        const size_t key_off = cur.offset();
        auto kscan = scan_json_string(cur, key_scratch);
        if (!kscan) {
          return unexpected<error>(std::move(kscan).error());
        }
        if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
          return ws;
        }
        if (!cur.consume(':')) {
          return cur.make_err(errc::expected_colon, "expected ':' after key");
        }

        if constexpr (N == 0) {
          if (!opts.allow_unknown_fields) {
            return make_error(errc::unknown_field, key_off,
                              "unknown field in JSON object");
          }
          if (auto sk = skip_json_value(cur, opts, depth + 1); !sk) {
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
                return read_json_value(cur, field, opts, depth + 1);
              });
          if (!dr) {
            return unexpected<error>(std::move(dr).error());
          }
          if (!*dr) {
            if (!opts.allow_unknown_fields) {
              return make_error(errc::unknown_field, key_off,
                                "unknown field in JSON object");
            }
            if (auto sk = skip_json_value(cur, opts, depth + 1); !sk) {
              return sk;
            }
          }
        }

        if (auto ws = skip_ws_and_comments(cur, opts); !ws) {
          return ws;
        }
        if (cur.consume('}')) {
          break;
        }
        if (!cur.consume(',')) {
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

}  // namespace iguana::json::detail
