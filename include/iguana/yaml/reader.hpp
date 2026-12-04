#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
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
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/core/utf8.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"
#include "iguana/yaml/options.hpp"

namespace iguana::yaml::detail {

struct yaml_state {
  codec::text_cursor cur{};
  size_t indent{0};
  bool at_eof{false};
};

[[nodiscard]] constexpr bool eq_icase(std::string_view a,
                                      std::string_view b) noexcept {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    char ca = a[i];
    char cb = b[i];
    if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
    if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
    if (ca != cb) return false;
  }
  return true;
}

inline void skip_hspace(codec::text_cursor& cur) noexcept {
  while (!cur.eof() && (cur.peek() == ' ' || cur.peek() == '\t')) {
    cur.advance();
  }
}

inline void skip_to_eol(codec::text_cursor& cur) noexcept {
  while (!cur.eof() && cur.peek() != '\r' && cur.peek() != '\n') {
    cur.advance();
  }
}

inline void consume_eol(codec::text_cursor& cur) noexcept {
  if (!cur.eof() && cur.peek() == '\r') {
    cur.advance();
    if (!cur.eof() && cur.peek() == '\n') {
      cur.advance();
    }
  }
  else if (!cur.eof() && cur.peek() == '\n') {
    cur.advance();
  }
}

[[nodiscard]] inline bool is_eol_or_eof(const codec::text_cursor& cur) noexcept {
  return cur.eof() || cur.peek() == '\r' || cur.peek() == '\n';
}

[[nodiscard]] inline bool is_doc_marker(const codec::text_cursor& cur,
                                        std::string_view marker) noexcept {
  if (cur.remaining() < marker.size()) return false;
  if (std::string_view(cur.cur(), marker.size()) != marker) return false;
  if (cur.remaining() == marker.size()) return true;
  const char next = cur.peek(marker.size());
  return next == ' ' || next == '\t' || next == '\r' || next == '\n' ||
         next == '#';
}

[[nodiscard]] inline bool is_seq_bullet(const codec::text_cursor& cur) noexcept {
  if (cur.eof() || cur.peek() != '-') return false;
  if (cur.remaining() == 1) return true;
  const char next = cur.peek(1);
  return next == ' ' || next == '\t' || next == '\r' || next == '\n';
}

[[nodiscard]] inline expected<void, error> advance_to_next_line(
    yaml_state& st) noexcept {
  while (true) {
    size_t spaces = 0;
    bool saw_tab = false;
    while (!st.cur.eof()) {
      const char ch = st.cur.peek();
      if (ch == ' ') {
        ++spaces;
        st.cur.advance();
      }
      else if (ch == '\t') {
        saw_tab = true;
        st.cur.advance();
      }
      else {
        break;
      }
    }

    if (st.cur.eof()) {
      st.at_eof = true;
      st.indent = 0;
      return {};
    }
    if (st.cur.peek() == '\r' || st.cur.peek() == '\n') {
      consume_eol(st.cur);
      continue;
    }
    if (st.cur.peek() == '#') {
      skip_to_eol(st.cur);
      consume_eol(st.cur);
      continue;
    }
    if (spaces == 0 && !saw_tab && is_doc_marker(st.cur, "---")) {
      st.cur.advance(3);
      skip_hspace(st.cur);
      if (st.cur.peek() == '#') {
        skip_to_eol(st.cur);
      }
      if (is_eol_or_eof(st.cur)) {
        consume_eol(st.cur);
        continue;
      }
      st.indent = 0;
      st.at_eof = false;
      return {};
    }
    if (spaces == 0 && !saw_tab && is_doc_marker(st.cur, "...")) {
      st.at_eof = true;
      st.indent = 0;
      return {};
    }
    if (saw_tab) {
      return st.cur.make_err(errc::invalid_indentation,
                             "tabs cannot be used for YAML indentation");
    }
    st.indent = spaces;
    st.at_eof = false;
    return {};
  }
}

[[nodiscard]] inline expected<void, error> finish_inline_and_advance(
    yaml_state& st) noexcept {
  skip_hspace(st.cur);
  if (st.cur.peek() == '#') {
    skip_to_eol(st.cur);
  }
  if (!is_eol_or_eof(st.cur)) {
    return st.cur.make_err(errc::trailing_characters,
                           "unexpected trailing characters on YAML line");
  }
  consume_eol(st.cur);
  return advance_to_next_line(st);
}

[[nodiscard]] inline expected<void, error> init_yaml_state(
    yaml_state& st, std::string_view input) noexcept {
  if (input.size() >= 3 && static_cast<unsigned char>(input[0]) == 0xEF &&
      static_cast<unsigned char>(input[1]) == 0xBB &&
      static_cast<unsigned char>(input[2]) == 0xBF) {
    input.remove_prefix(3);
  }
  st.cur = codec::text_cursor(input);
  st.indent = 0;
  st.at_eof = false;
  return advance_to_next_line(st);
}

[[nodiscard]] inline expected<std::string, error> parse_double_quoted(
    codec::text_cursor& cur) {
  if (!cur.consume('"')) {
    return cur.make_err(errc::expected_quote, "expected '\"'");
  }
  std::string out;
  const char* run_start = cur.cur();
  while (!cur.eof()) {
    const char c = cur.peek();
    if (c == '"') {
      out.append(cur.view_from(run_start));
      cur.advance();
      return out;
    }
    if (c == '\\') {
      out.append(cur.view_from(run_start));
      cur.advance();
      if (cur.eof()) {
        return cur.make_err(errc::unterminated_quote,
                            "unterminated escape in YAML string");
      }
      const char esc = cur.peek();
      cur.advance();
      switch (esc) {
        case '"':
          out.push_back('"');
          break;
        case '\\':
          out.push_back('\\');
          break;
        case '/':
          out.push_back('/');
          break;
        case '0':
          out.push_back('\0');
          break;
        case 'a':
          out.push_back('\a');
          break;
        case 'b':
          out.push_back('\b');
          break;
        case 't':
          out.push_back('\t');
          break;
        case 'n':
          out.push_back('\n');
          break;
        case 'v':
          out.push_back('\v');
          break;
        case 'f':
          out.push_back('\f');
          break;
        case 'r':
          out.push_back('\r');
          break;
        case ' ':
          out.push_back(' ');
          break;
        case 'u': {
          const char* p = cur.cur();
          auto ures = iguana::detail::decode_unicode_escape(
              p, cur.end(), cur.begin(), out);
          cur.set_cur(p);
          if (!ures) {
            return unexpected<error>(std::move(ures).error());
          }
          break;
        }
        default:
          return cur.make_err(errc::invalid_escape,
                              "invalid escape in YAML double-quoted string");
      }
      run_start = cur.cur();
      continue;
    }
    if (c == '\r' || c == '\n') {
      return cur.make_err(errc::unterminated_quote,
                          "unterminated double-quoted YAML string");
    }
    cur.advance();
  }
  return cur.make_err(errc::unterminated_quote,
                      "unterminated double-quoted YAML string");
}

[[nodiscard]] inline expected<std::string, error> parse_single_quoted(
    codec::text_cursor& cur) {
  if (!cur.consume('\'')) {
    return cur.make_err(errc::expected_quote, "expected '\''");
  }
  std::string out;
  const char* run_start = cur.cur();
  while (!cur.eof()) {
    const char c = cur.peek();
    if (c == '\'') {
      out.append(cur.view_from(run_start));
      cur.advance();
      if (cur.peek() == '\'') {
        out.push_back('\'');
        cur.advance();
        run_start = cur.cur();
        continue;
      }
      return out;
    }
    if (c == '\r' || c == '\n') {
      return cur.make_err(errc::unterminated_quote,
                          "unterminated single-quoted YAML string");
    }
    cur.advance();
  }
  return cur.make_err(errc::unterminated_quote,
                      "unterminated single-quoted YAML string");
}

[[nodiscard]] inline std::string_view parse_plain_scalar(
    codec::text_cursor& cur, bool in_flow, bool stop_at_colon) noexcept {
  const char* start = cur.cur();
  while (!cur.eof()) {
    const char c = cur.peek();
    if (c == '\r' || c == '\n') {
      break;
    }
    if (c == '#' && cur.cur() > start &&
        (*(cur.cur() - 1) == ' ' || *(cur.cur() - 1) == '\t')) {
      break;
    }
    if (in_flow && (c == ',' || c == ']' || c == '}')) {
      break;
    }
    if (stop_at_colon && c == ':') {
      const char next = cur.peek(1);
      if (next == '\0' || next == ' ' || next == '\t' || next == '\r' ||
          next == '\n' || (in_flow && (next == ',' || next == ']' || next == '}'))) {
        break;
      }
    }
    cur.advance();
  }
  std::string_view sv = cur.view_from(start);
  while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) {
    sv.remove_suffix(1);
  }
  return sv;
}

struct scalar_token {
  std::string_view view{};
  std::string owned{};
  bool quoted{false};
  bool has_owned{false};

  [[nodiscard]] std::string_view str() const noexcept {
    return has_owned ? std::string_view{owned} : view;
  }
};

[[nodiscard]] inline expected<scalar_token, error> read_scalar_token(
    codec::text_cursor& cur, bool in_flow, bool stop_at_colon) {
  scalar_token tok{};
  if (cur.peek() == '"') {
    auto s = parse_double_quoted(cur);
    if (!s) return unexpected<error>(std::move(s).error());
    tok.owned = std::move(*s);
    tok.quoted = true;
    tok.has_owned = true;
    return tok;
  }
  if (cur.peek() == '\'') {
    auto s = parse_single_quoted(cur);
    if (!s) return unexpected<error>(std::move(s).error());
    tok.owned = std::move(*s);
    tok.quoted = true;
    tok.has_owned = true;
    return tok;
  }
  tok.view = parse_plain_scalar(cur, in_flow, stop_at_colon);
  tok.quoted = false;
  tok.has_owned = false;
  return tok;
}

[[nodiscard]] constexpr bool is_yaml_null(std::string_view sv,
                                          bool quoted) noexcept {
  if (quoted) return false;
  return sv.empty() || sv == "~" || eq_icase(sv, "null");
}

template <typename T>
[[nodiscard]] inline expected<void, error> parse_scalar_into(
    const scalar_token& tok, size_t offset, T& val) {
  using U = std::remove_cvref_t<T>;
  const std::string_view sv = tok.str();
  if constexpr (bool_type<U>) {
    if (tok.quoted) {
      return make_error(errc::type_mismatch, offset,
                        "expected boolean, got quoted string");
    }
    if (eq_icase(sv, "true") || eq_icase(sv, "yes") || eq_icase(sv, "on")) {
      val = true;
      return {};
    }
    if (eq_icase(sv, "false") || eq_icase(sv, "no") || eq_icase(sv, "off")) {
      val = false;
      return {};
    }
    return make_error(errc::invalid_scalar, offset, "invalid YAML boolean");
  }
  else if constexpr (std::same_as<U, char>) {
    if (sv.size() != 1) {
      return make_error(errc::type_mismatch, offset,
                        "expected single character for char");
    }
    val = sv[0];
    return {};
  }
  else if constexpr (floating_type<U>) {
    if (tok.quoted) {
      return make_error(errc::type_mismatch, offset,
                        "expected number, got quoted string");
    }
    if (eq_icase(sv, ".nan")) {
      val = std::numeric_limits<U>::quiet_NaN();
      return {};
    }
    if (eq_icase(sv, ".inf") || eq_icase(sv, "+.inf")) {
      val = std::numeric_limits<U>::infinity();
      return {};
    }
    if (eq_icase(sv, "-.inf")) {
      val = -std::numeric_limits<U>::infinity();
      return {};
    }
    return iguana::detail::from_chars_exact(sv, val, offset);
  }
  else if constexpr (integral_type<U>) {
    if (tok.quoted) {
      return make_error(errc::type_mismatch, offset,
                        "expected integer, got quoted string");
    }
    return iguana::detail::from_chars_exact(sv, val, offset);
  }
  else if constexpr (enum_type<U>) {
    if (auto e = refl::name_to_enum<U>(sv)) {
      val = *e;
      return {};
    }
    std::underlying_type_t<U> raw{};
    auto r = iguana::detail::from_chars_exact(sv, raw, offset);
    if (!r) {
      return make_error(errc::invalid_argument, offset,
                        "unknown enum value in YAML");
    }
    val = static_cast<U>(raw);
    return {};
  }
  else if constexpr (string_type<U>) {
    if (is_yaml_null(sv, tok.quoted)) {
      val.clear();
      return {};
    }
    val.assign(sv);
    return {};
  }
  else if constexpr (string_view_type<U>) {
    if (tok.has_owned) {
      return make_error(
          errc::invalid_escape, offset,
          "cannot borrow quoted/escaped YAML string into std::string_view");
    }
    val = sv;
    return {};
  }
  else {
    return make_error(errc::type_mismatch, offset,
                      "cannot parse scalar into target type");
  }
}

template <typename K>
[[nodiscard]] inline expected<K, error> parse_yaml_map_key(
    const scalar_token& tok, size_t offset) {
  using U = std::remove_cvref_t<K>;
  if constexpr (string_type<U>) {
    return U(tok.str());
  }
  else if constexpr (string_view_type<U>) {
    if (tok.has_owned) {
      return make_error(errc::invalid_escape, offset,
                        "cannot borrow escaped YAML key into std::string_view");
    }
    return U(tok.str());
  }
  else if constexpr (arithmetic_type<U> || enum_type<U>) {
    U key{};
    scalar_token unquoted{tok.str(), {}, false, false};
    auto r = parse_scalar_into(unquoted, offset, key);
    if (!r) return unexpected<error>(std::move(r).error());
    return key;
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported YAML map key type");
    return make_error(errc::unsupported_type, offset, "unsupported key type");
  }
}

inline void skip_flow_ws(codec::text_cursor& cur) noexcept {
  while (!cur.eof()) {
    const char c = cur.peek();
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      cur.advance();
    }
    else if (c == '#') {
      skip_to_eol(cur);
    }
    else {
      break;
    }
  }
}

[[nodiscard]] inline expected<void, error> skip_flow_value(
    codec::text_cursor& cur, uint32_t depth, uint32_t max_depth) {
  if (depth > max_depth) {
    return cur.make_err(errc::max_depth_exceeded, "YAML nesting too deep");
  }
  skip_flow_ws(cur);
  if (cur.eof()) {
    return cur.make_err(errc::unexpected_eof, "unexpected EOF in YAML flow");
  }
  const char ch = cur.peek();
  if (ch == '[') {
    cur.advance();
    skip_flow_ws(cur);
    if (cur.consume(']')) return {};
    while (true) {
      if (auto r = skip_flow_value(cur, depth + 1, max_depth); !r) return r;
      skip_flow_ws(cur);
      if (cur.consume(']')) return {};
      if (!cur.consume(',')) {
        return cur.make_err(errc::invalid_flow_syntax,
                            "expected ',' or ']' in YAML flow sequence");
      }
      skip_flow_ws(cur);
      if (cur.consume(']')) return {};
    }
  }
  if (ch == '{') {
    cur.advance();
    skip_flow_ws(cur);
    if (cur.consume('}')) return {};
    while (true) {
      auto kt = read_scalar_token(cur, true, true);
      if (!kt) return unexpected<error>(std::move(kt).error());
      skip_flow_ws(cur);
      if (!cur.consume(':')) {
        return cur.make_err(errc::expected_colon_yaml,
                            "expected ':' in YAML flow mapping");
      }
      if (auto r = skip_flow_value(cur, depth + 1, max_depth); !r) return r;
      skip_flow_ws(cur);
      if (cur.consume('}')) return {};
      if (!cur.consume(',')) {
        return cur.make_err(errc::invalid_flow_syntax,
                            "expected ',' or '}' in YAML flow mapping");
      }
      skip_flow_ws(cur);
      if (cur.consume('}')) return {};
    }
  }
  auto st = read_scalar_token(cur, true, false);
  if (!st) return unexpected<error>(std::move(st).error());
  return {};
}

[[nodiscard]] constexpr bool is_fatal_yaml_variant_err(errc c) noexcept {
  return c == errc::max_depth_exceeded || c == errc::invalid_indentation ||
         c == errc::unterminated_quote;
}

template <typename T>
[[nodiscard]] expected<void, error> read_yaml_flow_value(
    codec::text_cursor& cur, T& val, const read_options& opts, uint32_t depth);

template <typename T>
[[nodiscard]] expected<void, error> read_yaml_block_value(
    yaml_state& st, T& val, const read_options& opts, uint32_t depth,
    size_t block_indent);

template <typename T>
[[nodiscard]] expected<void, error> read_yaml_after_colon_or_dash(
    yaml_state& st, T& val, const read_options& opts, uint32_t depth,
    size_t owner_indent);

template <typename T>
[[nodiscard]] inline expected<void, error> set_yaml_empty_value(
    T& val, size_t offset) {
  using U = std::remove_cvref_t<T>;
  if constexpr (optional_type<U> || smart_ptr_type<U>) {
    val.reset();
    return {};
  }
  else if constexpr (variant_type<U>) {
    if constexpr (std::same_as<std::variant_alternative_t<0, U>,
                               std::monostate>) {
      val.template emplace<0>();
      return {};
    }
    return make_error(errc::type_mismatch, offset,
                      "null cannot initialize variant without monostate");
  }
  else if constexpr (string_type<U>) {
    val.clear();
    return {};
  }
  else if constexpr (string_view_type<U>) {
    val = {};
    return {};
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     map_container<U>) {
    val.clear();
    return {};
  }
  else if constexpr (refl::reflectable<U>) {
    constexpr size_t N = refl::meta<U>::count;
    if constexpr (N > 0) {
      bool missing_req = false;
      std::string_view missing_name;
      [&]<size_t... Is>(std::index_sequence<Is...>) {
        (([&] {
           if constexpr (refl::meta<U>::template field_info<Is>::is_required) {
             if (!missing_req) {
               missing_req = true;
               missing_name = refl::meta<U>::template field_info<Is>::name;
             }
           }
         })(),
         ...);
      }(std::make_index_sequence<N>{});
      if (missing_req) {
        return make_error(errc::missing_required_field, offset, missing_name);
      }
    }
    return {};
  }
  else {
    return make_error(errc::invalid_scalar, offset,
                      "empty/null YAML value for non-nullable field");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> read_yaml_flow_value(
    codec::text_cursor& cur, T& val, const read_options& opts, uint32_t depth) {
  if (depth > opts.max_depth) {
    return cur.make_err(errc::max_depth_exceeded, "YAML nesting too deep");
  }
  skip_flow_ws(cur);
  if (cur.eof()) {
    return cur.make_err(errc::unexpected_eof, "unexpected EOF in YAML flow");
  }

  using U = std::remove_cvref_t<T>;
  const size_t start_off = cur.offset();

  if constexpr (codec::has_custom_reader<U, format, codec::text_cursor,
                                         read_options>) {
    return codec::invoke_custom_reader<format>(val, cur, opts);
  }
  else if constexpr (optional_type<U>) {
    if (cur.peek() != '[' && cur.peek() != '{' && cur.peek() != '"' &&
        cur.peek() != '\'') {
      const char* saved = cur.save();
      auto tok = read_scalar_token(cur, true, false);
      if (tok && is_yaml_null(tok->str(), tok->quoted)) {
        val.reset();
        return {};
      }
      cur.restore(saved);
    }
    if (!val.has_value()) val.emplace();
    return read_yaml_flow_value(cur, *val, opts, depth);
  }
  else if constexpr (unique_ptr_type<U>) {
    if (cur.peek() != '[' && cur.peek() != '{' && cur.peek() != '"' &&
        cur.peek() != '\'') {
      const char* saved = cur.save();
      auto tok = read_scalar_token(cur, true, false);
      if (tok && is_yaml_null(tok->str(), tok->quoted)) {
        val.reset();
        return {};
      }
      cur.restore(saved);
    }
    if (!val) val = std::make_unique<typename U::element_type>();
    return read_yaml_flow_value(cur, *val, opts, depth);
  }
  else if constexpr (shared_ptr_type<U>) {
    if (cur.peek() != '[' && cur.peek() != '{' && cur.peek() != '"' &&
        cur.peek() != '\'') {
      const char* saved = cur.save();
      auto tok = read_scalar_token(cur, true, false);
      if (tok && is_yaml_null(tok->str(), tok->quoted)) {
        val.reset();
        return {};
      }
      cur.restore(saved);
    }
    if (!val) val = std::make_shared<typename U::element_type>();
    return read_yaml_flow_value(cur, *val, opts, depth);
  }
  else if constexpr (variant_type<U>) {
    const char* saved = cur.save();
    constexpr size_t N = std::variant_size_v<U>;
    bool matched = false;
    error fatal_err{};
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto try_alt = [&](auto idx_c) -> bool {
        if (matched || fatal_err.code != errc::ok) return true;
        constexpr size_t I = decltype(idx_c)::value;
        using alt_t = std::variant_alternative_t<I, U>;
        cur.restore(saved);
        if constexpr (std::same_as<alt_t, std::monostate>) {
          auto tok = read_scalar_token(cur, true, false);
          if (!tok && is_fatal_yaml_variant_err(tok.error().code)) {
            fatal_err = std::move(tok).error();
            return true;
          }
          if (tok && is_yaml_null(tok->str(), tok->quoted)) {
            val.template emplace<I>();
            matched = true;
            return true;
          }
          return false;
        }
        else {
          alt_t cand{};
          auto r = read_yaml_flow_value(cur, cand, opts, depth);
          if (r.has_value()) {
            val.template emplace<I>(std::move(cand));
            matched = true;
            return true;
          }
          if (is_fatal_yaml_variant_err(r.error().code)) {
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
      return make_error(errc::type_mismatch, start_off,
                        "no variant alternative matched YAML flow value");
    }
    return {};
  }
  else if constexpr (sequence_container<U> || set_container<U>) {
    if (!cur.consume('[')) {
      return cur.make_err(errc::invalid_flow_syntax,
                          "expected '[' for YAML flow sequence");
    }
    val.clear();
    skip_flow_ws(cur);
    if (cur.consume(']')) return {};
    while (true) {
      typename U::value_type item{};
      if (auto r = read_yaml_flow_value(cur, item, opts, depth + 1); !r) {
        return r;
      }
      if constexpr (sequence_container<U>) {
        val.push_back(std::move(item));
      }
      else {
        val.insert(std::move(item));
      }
      skip_flow_ws(cur);
      if (cur.consume(']')) return {};
      if (!cur.consume(',')) {
        return cur.make_err(errc::invalid_flow_syntax,
                            "expected ',' or ']' in YAML flow sequence");
      }
      skip_flow_ws(cur);
      if (cur.consume(']')) return {};
    }
  }
  else if constexpr (fixed_array_type<U>) {
    if (!cur.consume('[')) {
      return cur.make_err(errc::invalid_flow_syntax, "expected '['");
    }
    const size_t cap = std::size(val);
    size_t idx = 0;
    skip_flow_ws(cur);
    if (!cur.consume(']')) {
      while (true) {
        if (idx >= cap) {
          return cur.make_err(errc::type_mismatch,
                              "YAML flow array exceeds fixed array size");
        }
        if (auto r = read_yaml_flow_value(cur, val[idx], opts, depth + 1); !r) {
          return r;
        }
        ++idx;
        skip_flow_ws(cur);
        if (cur.consume(']')) break;
        if (!cur.consume(',')) {
          return cur.make_err(errc::invalid_flow_syntax, "expected ',' or ']'");
        }
        skip_flow_ws(cur);
        if (cur.consume(']')) break;
      }
    }
    if (idx != cap) {
      return cur.make_err(errc::type_mismatch,
                          "YAML array size mismatch for fixed array");
    }
    return {};
  }
  else if constexpr (pair_type<U>) {
    if (!cur.consume('[')) {
      return cur.make_err(errc::invalid_flow_syntax, "expected '[' for pair");
    }
    if (auto r1 = read_yaml_flow_value(cur, val.first, opts, depth + 1); !r1) {
      return r1;
    }
    skip_flow_ws(cur);
    if (!cur.consume(',')) {
      return cur.make_err(errc::invalid_flow_syntax, "expected ',' in pair");
    }
    if (auto r2 = read_yaml_flow_value(cur, val.second, opts, depth + 1); !r2) {
      return r2;
    }
    skip_flow_ws(cur);
    (void)cur.consume(',');
    skip_flow_ws(cur);
    if (!cur.consume(']')) {
      return cur.make_err(errc::invalid_flow_syntax, "expected ']'");
    }
    return {};
  }
  else if constexpr (tuple_type<U>) {
    if (!cur.consume('[')) {
      return cur.make_err(errc::invalid_flow_syntax, "expected '[' for tuple");
    }
    constexpr size_t N = std::tuple_size_v<U>;
    skip_flow_ws(cur);
    if constexpr (N == 0) {
      if (!cur.consume(']')) {
        return cur.make_err(errc::invalid_flow_syntax, "expected ']'");
      }
      return {};
    }
    else {
      expected<void, error> status{};
      [&]<size_t... Is>(std::index_sequence<Is...>) {
        auto step = [&](auto idx_c) -> bool {
          constexpr size_t I = decltype(idx_c)::value;
          if constexpr (I > 0) {
            skip_flow_ws(cur);
            if (!cur.consume(',')) {
              status = cur.make_err(errc::invalid_flow_syntax,
                                    "expected ',' in flow tuple");
              return false;
            }
          }
          auto r = read_yaml_flow_value(cur, std::get<I>(val), opts, depth + 1);
          if (!r) {
            status = std::move(r);
            return false;
          }
          return true;
        };
        (step(std::integral_constant<size_t, Is>{}) && ...);
      }(std::make_index_sequence<N>{});
      if (!status) return status;
      skip_flow_ws(cur);
      (void)cur.consume(',');
      skip_flow_ws(cur);
      if (!cur.consume(']')) {
        return cur.make_err(errc::invalid_flow_syntax, "expected ']'");
      }
      return {};
    }
  }
  else if constexpr (map_container<U>) {
    if (!cur.consume('{')) {
      return cur.make_err(errc::invalid_flow_syntax, "expected '{'");
    }
    val.clear();
    skip_flow_ws(cur);
    if (cur.consume('}')) return {};
    using key_t = typename U::key_type;
    using mapped_t = typename U::mapped_type;
    while (true) {
      const size_t key_off = cur.offset();
      auto kt = read_scalar_token(cur, true, true);
      if (!kt) return unexpected<error>(std::move(kt).error());
      auto parsed_key = parse_yaml_map_key<key_t>(*kt, key_off);
      if (!parsed_key) return unexpected<error>(std::move(parsed_key).error());
      skip_flow_ws(cur);
      if (!cur.consume(':')) {
        return cur.make_err(errc::expected_colon_yaml,
                            "expected ':' in YAML flow mapping");
      }
      mapped_t mv{};
      if (auto vr = read_yaml_flow_value(cur, mv, opts, depth + 1); !vr) {
        return vr;
      }
      val.insert_or_assign(std::move(*parsed_key), std::move(mv));
      skip_flow_ws(cur);
      if (cur.consume('}')) return {};
      if (!cur.consume(',')) {
        return cur.make_err(errc::invalid_flow_syntax, "expected ',' or '}'");
      }
      skip_flow_ws(cur);
      if (cur.consume('}')) return {};
    }
  }
  else if constexpr (refl::reflectable<U>) {
    if (!cur.consume('{')) {
      return cur.make_err(errc::invalid_flow_syntax, "expected '{'");
    }
    constexpr size_t N = refl::meta<U>::count;
    constexpr bool has_req = [&]<size_t... Is>(std::index_sequence<Is...>) {
      return (false || ... ||
              refl::meta<U>::template field_info<Is>::is_required);
    }(std::make_index_sequence<N>{});
    std::array<bool, (N > 0 ? N : 1)> seen{};
    [[maybe_unused]] const size_t obj_off = cur.offset();

    skip_flow_ws(cur);
    if (!cur.consume('}')) {
      size_t hint_idx = 0;
      while (true) {
        const size_t key_off = cur.offset();
        auto kt = read_scalar_token(cur, true, true);
        if (!kt) return unexpected<error>(std::move(kt).error());
        skip_flow_ws(cur);
        if (!cur.consume(':')) {
          return cur.make_err(errc::expected_colon_yaml,
                              "expected ':' in YAML flow mapping");
        }
        if constexpr (N == 0) {
          if (!opts.allow_unknown_fields) {
            return make_error(errc::unknown_field, key_off,
                              "unknown field in YAML");
          }
          if (auto sk = skip_flow_value(cur, depth + 1, opts.max_depth); !sk) {
            return sk;
          }
        }
        else {
          auto dr = refl::dispatch_by_name_with_hint(
              val, kt->str(), hint_idx,
              [&](auto& field, auto info) -> expected<void, error> {
                if constexpr (has_req) {
                  seen[decltype(info)::index] = true;
                }
                return read_yaml_flow_value(cur, field, opts, depth + 1);
              });
          if (!dr) return unexpected<error>(std::move(dr).error());
          if (!*dr) {
            if (!opts.allow_unknown_fields) {
              return make_error(errc::unknown_field, key_off,
                                "unknown field in YAML");
            }
            if (auto sk = skip_flow_value(cur, depth + 1, opts.max_depth);
                !sk) {
              return sk;
            }
          }
        }
        skip_flow_ws(cur);
        if (cur.consume('}')) break;
        if (!cur.consume(',')) {
          return cur.make_err(errc::invalid_flow_syntax, "expected ',' or '}'");
        }
        skip_flow_ws(cur);
        if (cur.consume('}')) break;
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
                  errc::missing_required_field, obj_off,
                  refl::meta<U>::template field_info<I>::name);
              return false;
            }
          }
          return true;
        };
        (chk(std::integral_constant<size_t, Is>{}) && ...);
      }(std::make_index_sequence<N>{});
      if (!req_status) return req_status;
    }
    return {};
  }
  else {
    auto tok = read_scalar_token(cur, true, false);
    if (!tok) return unexpected<error>(std::move(tok).error());
    return parse_scalar_into(*tok, start_off, val);
  }
}

[[nodiscard]] inline expected<void, error> skip_unknown_yaml_after_colon(
    yaml_state& st, size_t owner_indent, uint32_t depth, uint32_t max_depth) {
  skip_hspace(st.cur);
  if (st.cur.peek() == '#' || is_eol_or_eof(st.cur)) {
    if (st.cur.peek() == '#') skip_to_eol(st.cur);
    consume_eol(st.cur);
    if (auto adv = advance_to_next_line(st); !adv) return adv;
    while (!st.at_eof &&
           (st.indent > owner_indent ||
            (st.indent == owner_indent && is_seq_bullet(st.cur)))) {
      skip_to_eol(st.cur);
      consume_eol(st.cur);
      if (auto adv = advance_to_next_line(st); !adv) return adv;
    }
    return {};
  }
  if (st.cur.peek() == '[' || st.cur.peek() == '{') {
    if (auto sk = skip_flow_value(st.cur, depth + 1, max_depth); !sk) return sk;
    return finish_inline_and_advance(st);
  }
  auto tok = read_scalar_token(st.cur, false, false);
  if (!tok) return unexpected<error>(std::move(tok).error());
  return finish_inline_and_advance(st);
}

template <typename T>
[[nodiscard]] expected<void, error> read_yaml_inline_value(
    yaml_state& st, T& val, const read_options& opts, uint32_t depth) {
  using U = std::remove_cvref_t<T>;
  const size_t start_off = st.cur.offset();

  if (st.cur.peek() == '[' || st.cur.peek() == '{') {
    auto r = read_yaml_flow_value(st.cur, val, opts, depth);
    if (!r) return r;
    return finish_inline_and_advance(st);
  }

  if constexpr (codec::has_custom_reader<U, format, codec::text_cursor,
                                         read_options>) {
    auto r = codec::invoke_custom_reader<format>(val, st.cur, opts);
    if (!r) return r;
    return finish_inline_and_advance(st);
  }
  else if constexpr (optional_type<U>) {
    auto tok = read_scalar_token(st.cur, false, true);
    if (!tok) return unexpected<error>(std::move(tok).error());
    if (is_yaml_null(tok->str(), tok->quoted)) {
      val.reset();
      return finish_inline_and_advance(st);
    }
    if (!val.has_value()) val.emplace();
    auto r = parse_scalar_into(*tok, start_off, *val);
    if (!r) return r;
    return finish_inline_and_advance(st);
  }
  else if constexpr (unique_ptr_type<U>) {
    auto tok = read_scalar_token(st.cur, false, true);
    if (!tok) return unexpected<error>(std::move(tok).error());
    if (is_yaml_null(tok->str(), tok->quoted)) {
      val.reset();
      return finish_inline_and_advance(st);
    }
    if (!val) val = std::make_unique<typename U::element_type>();
    auto r = parse_scalar_into(*tok, start_off, *val);
    if (!r) return r;
    return finish_inline_and_advance(st);
  }
  else if constexpr (shared_ptr_type<U>) {
    auto tok = read_scalar_token(st.cur, false, true);
    if (!tok) return unexpected<error>(std::move(tok).error());
    if (is_yaml_null(tok->str(), tok->quoted)) {
      val.reset();
      return finish_inline_and_advance(st);
    }
    if (!val) val = std::make_shared<typename U::element_type>();
    auto r = parse_scalar_into(*tok, start_off, *val);
    if (!r) return r;
    return finish_inline_and_advance(st);
  }
  else if constexpr (variant_type<U>) {
    yaml_state saved = st;
    constexpr size_t N = std::variant_size_v<U>;
    bool matched = false;
    error fatal_err{};
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto try_alt = [&](auto idx_c) -> bool {
        if (matched || fatal_err.code != errc::ok) return true;
        constexpr size_t I = decltype(idx_c)::value;
        using alt_t = std::variant_alternative_t<I, U>;
        st = saved;
        if constexpr (std::same_as<alt_t, std::monostate>) {
          auto tok = read_scalar_token(st.cur, false, true);
          if (!tok && is_fatal_yaml_variant_err(tok.error().code)) {
            fatal_err = std::move(tok).error();
            return true;
          }
          if (tok && is_yaml_null(tok->str(), tok->quoted) &&
              finish_inline_and_advance(st).has_value()) {
            val.template emplace<I>();
            matched = true;
            return true;
          }
          return false;
        }
        else {
          alt_t cand{};
          auto r = read_yaml_inline_value(st, cand, opts, depth);
          if (r.has_value()) {
            val.template emplace<I>(std::move(cand));
            matched = true;
            return true;
          }
          if (is_fatal_yaml_variant_err(r.error().code)) {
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
      st = saved;
      return make_error(errc::type_mismatch, start_off,
                        "no variant alternative matched inline YAML value");
    }
    return {};
  }
  else {
    auto tok = read_scalar_token(st.cur, false, true);
    if (!tok) return unexpected<error>(std::move(tok).error());
    auto r = parse_scalar_into(*tok, start_off, val);
    if (!r) return r;
    return finish_inline_and_advance(st);
  }
}

template <typename T>
[[nodiscard]] expected<void, error> read_yaml_after_colon_or_dash(
    yaml_state& st, T& val, const read_options& opts, uint32_t depth,
    size_t owner_indent) {
  if (depth > opts.max_depth) {
    return st.cur.make_err(errc::max_depth_exceeded, "YAML nesting too deep");
  }
  using U = std::remove_cvref_t<T>;
  skip_hspace(st.cur);
  if (!st.cur.eof() && st.cur.peek() != '#' && !is_eol_or_eof(st.cur)) {
    return read_yaml_inline_value(st, val, opts, depth);
  }

  const size_t empty_off = st.cur.offset();
  if (st.cur.peek() == '#') skip_to_eol(st.cur);
  consume_eol(st.cur);
  if (auto adv = advance_to_next_line(st); !adv) return adv;

  if (st.at_eof) {
    return set_yaml_empty_value(val, empty_off);
  }
  if (st.indent > owner_indent) {
    return read_yaml_block_value(st, val, opts, depth, st.indent);
  }
  if constexpr (sequence_container<U> || set_container<U> ||
                fixed_array_type<U> || pair_type<U> || tuple_type<U> ||
                optional_type<U> || smart_ptr_type<U> || variant_type<U>) {
    if (st.indent == owner_indent && is_seq_bullet(st.cur)) {
      return read_yaml_block_value(st, val, opts, depth, st.indent);
    }
  }
  return set_yaml_empty_value(val, empty_off);
}

template <typename ElemT>
[[nodiscard]] expected<void, error> read_yaml_seq_item(
    yaml_state& st, ElemT& elem, const read_options& opts, uint32_t depth,
    size_t seq_indent) {
  using E = std::remove_cvref_t<ElemT>;
  if constexpr (optional_type<E>) {
    if (st.cur.peek() != '[' && st.cur.peek() != '{') {
      const char* saved = st.cur.save();
      skip_hspace(st.cur);
      if (is_eol_or_eof(st.cur) || st.cur.peek() == '#') {
        st.cur.restore(saved);
        return read_yaml_after_colon_or_dash(st, elem, opts, depth, seq_indent);
      }
      if (st.cur.peek() != '"' && st.cur.peek() != '\'') {
        auto tok = read_scalar_token(st.cur, false, false);
        if (tok && is_yaml_null(tok->str(), tok->quoted)) {
          elem.reset();
          return finish_inline_and_advance(st);
        }
      }
      st.cur.restore(saved);
    }
    if (!elem.has_value()) elem.emplace();
    return read_yaml_seq_item(st, *elem, opts, depth, seq_indent);
  }
  else if constexpr (unique_ptr_type<E>) {
    const char* saved = st.cur.save();
    skip_hspace(st.cur);
    if (!is_eol_or_eof(st.cur) && st.cur.peek() != '#' &&
        st.cur.peek() != '"' && st.cur.peek() != '\'' &&
        st.cur.peek() != '[' && st.cur.peek() != '{') {
      auto tok = read_scalar_token(st.cur, false, false);
      if (tok && is_yaml_null(tok->str(), tok->quoted)) {
        elem.reset();
        return finish_inline_and_advance(st);
      }
    }
    st.cur.restore(saved);
    if (!elem) elem = std::make_unique<typename E::element_type>();
    return read_yaml_seq_item(st, *elem, opts, depth, seq_indent);
  }
  else if constexpr (shared_ptr_type<E>) {
    const char* saved = st.cur.save();
    skip_hspace(st.cur);
    if (!is_eol_or_eof(st.cur) && st.cur.peek() != '#' &&
        st.cur.peek() != '"' && st.cur.peek() != '\'' &&
        st.cur.peek() != '[' && st.cur.peek() != '{') {
      auto tok = read_scalar_token(st.cur, false, false);
      if (tok && is_yaml_null(tok->str(), tok->quoted)) {
        elem.reset();
        return finish_inline_and_advance(st);
      }
    }
    st.cur.restore(saved);
    if (!elem) elem = std::make_shared<typename E::element_type>();
    return read_yaml_seq_item(st, *elem, opts, depth, seq_indent);
  }
  else {
    size_t spaces = 0;
    while (!st.cur.eof() && st.cur.peek() == ' ') {
      ++spaces;
      st.cur.advance();
    }
    if (st.cur.peek() == '\t') {
      ++spaces;
      st.cur.advance();
    }
    if (st.cur.peek() == '#' || is_eol_or_eof(st.cur)) {
      return read_yaml_after_colon_or_dash(st, elem, opts, depth, seq_indent);
    }
    if (st.cur.peek() == '[' || st.cur.peek() == '{') {
      return read_yaml_inline_value(st, elem, opts, depth);
    }
    if constexpr ((refl::reflectable<E> || map_container<E>) &&
                  !codec::has_custom_reader<E, format, codec::text_cursor,
                                            read_options>) {
      st.indent = seq_indent + 1 + spaces;
      return read_yaml_block_value(st, elem, opts, depth, st.indent);
    }
    else if constexpr (sequence_container<E> || set_container<E> ||
                       fixed_array_type<E> || pair_type<E> || tuple_type<E>) {
      if (is_seq_bullet(st.cur)) {
        st.indent = seq_indent + 1 + spaces;
        return read_yaml_block_value(st, elem, opts, depth, st.indent);
      }
      return read_yaml_inline_value(st, elem, opts, depth);
    }
    else if constexpr (variant_type<E>) {
      yaml_state saved = st;
      const size_t start_off = st.cur.offset();
      constexpr size_t N = std::variant_size_v<E>;
      bool matched = false;
      error fatal_err{};
      [&]<size_t... Is>(std::index_sequence<Is...>) {
        auto try_alt = [&](auto idx_c) -> bool {
          if (matched || fatal_err.code != errc::ok) return true;
          constexpr size_t I = decltype(idx_c)::value;
          using alt_t = std::variant_alternative_t<I, E>;
          st = saved;
          if constexpr (std::same_as<alt_t, std::monostate>) {
            auto tok = read_scalar_token(st.cur, false, true);
            if (!tok && is_fatal_yaml_variant_err(tok.error().code)) {
              fatal_err = std::move(tok).error();
              return true;
            }
            if (tok && is_yaml_null(tok->str(), tok->quoted) &&
                finish_inline_and_advance(st).has_value()) {
              elem.template emplace<I>();
              matched = true;
              return true;
            }
            return false;
          }
          else {
            alt_t cand{};
            expected<void, error> r{};
            if constexpr ((refl::reflectable<alt_t> || map_container<alt_t>) &&
                          !codec::has_custom_reader<alt_t, format,
                                                    codec::text_cursor,
                                                    read_options>) {
              st.indent = seq_indent + 1 + spaces;
              r = read_yaml_block_value(st, cand, opts, depth, st.indent);
            }
            else if constexpr (sequence_container<alt_t> ||
                               set_container<alt_t> || fixed_array_type<alt_t> ||
                               pair_type<alt_t> || tuple_type<alt_t>) {
              if (is_seq_bullet(st.cur)) {
                st.indent = seq_indent + 1 + spaces;
                r = read_yaml_block_value(st, cand, opts, depth, st.indent);
              }
              else {
                r = read_yaml_inline_value(st, cand, opts, depth);
              }
            }
            else {
              r = read_yaml_inline_value(st, cand, opts, depth);
            }
            if (r.has_value()) {
              elem.template emplace<I>(std::move(cand));
              matched = true;
              return true;
            }
            if (is_fatal_yaml_variant_err(r.error().code)) {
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
        st = saved;
        return make_error(errc::type_mismatch, start_off,
                          "no variant alternative matched YAML sequence item");
      }
      return {};
    }
    else {
      return read_yaml_inline_value(st, elem, opts, depth);
    }
  }
}

template <typename T>
[[nodiscard]] expected<void, error> read_yaml_block_value(
    yaml_state& st, T& val, const read_options& opts, uint32_t depth,
    size_t block_indent) {
  if (depth > opts.max_depth) {
    return st.cur.make_err(errc::max_depth_exceeded, "YAML nesting too deep");
  }
  using U = std::remove_cvref_t<T>;

  if (st.at_eof) {
    return set_yaml_empty_value(val, st.cur.offset());
  }

  if constexpr (codec::has_custom_reader<U, format, codec::text_cursor,
                                         read_options>) {
    auto r = codec::invoke_custom_reader<format>(val, st.cur, opts);
    if (!r) return r;
    return finish_inline_and_advance(st);
  }
  else if constexpr (optional_type<U>) {
    if (st.cur.peek() != '[' && st.cur.peek() != '{' && st.cur.peek() != '"' &&
        st.cur.peek() != '\'' && !is_seq_bullet(st.cur)) {
      const char* saved = st.cur.save();
      auto tok = read_scalar_token(st.cur, false, true);
      if (tok && is_yaml_null(tok->str(), tok->quoted) && st.cur.peek() != ':') {
        val.reset();
        return finish_inline_and_advance(st);
      }
      st.cur.restore(saved);
    }
    if (!val.has_value()) val.emplace();
    return read_yaml_block_value(st, *val, opts, depth, block_indent);
  }
  else if constexpr (unique_ptr_type<U>) {
    if (st.cur.peek() != '[' && st.cur.peek() != '{' && st.cur.peek() != '"' &&
        st.cur.peek() != '\'' && !is_seq_bullet(st.cur)) {
      const char* saved = st.cur.save();
      auto tok = read_scalar_token(st.cur, false, true);
      if (tok && is_yaml_null(tok->str(), tok->quoted) && st.cur.peek() != ':') {
        val.reset();
        return finish_inline_and_advance(st);
      }
      st.cur.restore(saved);
    }
    if (!val) val = std::make_unique<typename U::element_type>();
    return read_yaml_block_value(st, *val, opts, depth, block_indent);
  }
  else if constexpr (shared_ptr_type<U>) {
    if (st.cur.peek() != '[' && st.cur.peek() != '{' && st.cur.peek() != '"' &&
        st.cur.peek() != '\'' && !is_seq_bullet(st.cur)) {
      const char* saved = st.cur.save();
      auto tok = read_scalar_token(st.cur, false, true);
      if (tok && is_yaml_null(tok->str(), tok->quoted) && st.cur.peek() != ':') {
        val.reset();
        return finish_inline_and_advance(st);
      }
      st.cur.restore(saved);
    }
    if (!val) val = std::make_shared<typename U::element_type>();
    return read_yaml_block_value(st, *val, opts, depth, block_indent);
  }
  else if constexpr (variant_type<U>) {
    yaml_state saved = st;
    const size_t start_off = st.cur.offset();
    constexpr size_t N = std::variant_size_v<U>;
    bool matched = false;
    error fatal_err{};
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto try_alt = [&](auto idx_c) -> bool {
        if (matched || fatal_err.code != errc::ok) return true;
        constexpr size_t I = decltype(idx_c)::value;
        using alt_t = std::variant_alternative_t<I, U>;
        st = saved;
        if constexpr (std::same_as<alt_t, std::monostate>) {
          auto tok = read_scalar_token(st.cur, false, true);
          if (!tok && is_fatal_yaml_variant_err(tok.error().code)) {
            fatal_err = std::move(tok).error();
            return true;
          }
          if (tok && is_yaml_null(tok->str(), tok->quoted) &&
              finish_inline_and_advance(st).has_value()) {
            val.template emplace<I>();
            matched = true;
            return true;
          }
          return false;
        }
        else {
          alt_t cand{};
          auto r = read_yaml_block_value(st, cand, opts, depth, block_indent);
          if (r.has_value()) {
            val.template emplace<I>(std::move(cand));
            matched = true;
            return true;
          }
          if (is_fatal_yaml_variant_err(r.error().code)) {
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
      st = saved;
      return make_error(errc::type_mismatch, start_off,
                        "no variant alternative matched YAML block value");
    }
    return {};
  }
  else if constexpr (sequence_container<U> || set_container<U>) {
    if (st.cur.peek() == '[') {
      return read_yaml_inline_value(st, val, opts, depth);
    }
    val.clear();
    while (!st.at_eof && st.indent == block_indent && is_seq_bullet(st.cur)) {
      st.cur.advance();  // '-'
      typename U::value_type item{};
      if (auto r = read_yaml_seq_item(st, item, opts, depth + 1, block_indent);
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
    if (!st.at_eof && st.indent > block_indent) {
      return st.cur.make_err(errc::invalid_indentation,
                             "unexpected extra indentation in YAML sequence");
    }
    return {};
  }
  else if constexpr (fixed_array_type<U>) {
    if (st.cur.peek() == '[') {
      return read_yaml_inline_value(st, val, opts, depth);
    }
    const size_t cap = std::size(val);
    size_t idx = 0;
    while (!st.at_eof && st.indent == block_indent && is_seq_bullet(st.cur)) {
      if (idx >= cap) {
        return st.cur.make_err(errc::type_mismatch,
                               "YAML sequence exceeds fixed array capacity");
      }
      st.cur.advance();  // '-'
      if (auto r =
              read_yaml_seq_item(st, val[idx], opts, depth + 1, block_indent);
          !r) {
        return r;
      }
      ++idx;
    }
    if (idx != cap) {
      return st.cur.make_err(errc::type_mismatch,
                             "YAML sequence size does not match fixed array");
    }
    return {};
  }
  else if constexpr (pair_type<U>) {
    if (st.cur.peek() == '[') {
      return read_yaml_inline_value(st, val, opts, depth);
    }
    if (st.at_eof || st.indent != block_indent || !is_seq_bullet(st.cur)) {
      return st.cur.make_err(errc::invalid_sequence_item,
                             "expected first item for pair");
    }
    st.cur.advance();
    if (auto r1 = read_yaml_seq_item(st, val.first, opts, depth + 1,
                                     block_indent);
        !r1) {
      return r1;
    }
    if (st.at_eof || st.indent != block_indent || !is_seq_bullet(st.cur)) {
      return st.cur.make_err(errc::invalid_sequence_item,
                             "expected second item for pair");
    }
    st.cur.advance();
    return read_yaml_seq_item(st, val.second, opts, depth + 1, block_indent);
  }
  else if constexpr (tuple_type<U>) {
    if (st.cur.peek() == '[') {
      return read_yaml_inline_value(st, val, opts, depth);
    }
    constexpr size_t N = std::tuple_size_v<U>;
    expected<void, error> status{};
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto step = [&](auto idx_c) -> bool {
        constexpr size_t I = decltype(idx_c)::value;
        if (st.at_eof || st.indent != block_indent || !is_seq_bullet(st.cur)) {
          status = st.cur.make_err(errc::invalid_sequence_item,
                                   "expected sequence item for tuple");
          return false;
        }
        st.cur.advance();
        auto r = read_yaml_seq_item(st, std::get<I>(val), opts, depth + 1,
                                    block_indent);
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
    if (st.cur.peek() == '{') {
      return read_yaml_inline_value(st, val, opts, depth);
    }
    val.clear();
    using key_t = typename U::key_type;
    using mapped_t = typename U::mapped_type;
    while (!st.at_eof && st.indent == block_indent && !is_seq_bullet(st.cur)) {
      const size_t key_off = st.cur.offset();
      auto kt = read_scalar_token(st.cur, false, true);
      if (!kt) return unexpected<error>(std::move(kt).error());
      skip_hspace(st.cur);
      if (!st.cur.consume(':')) {
        return st.cur.make_err(errc::expected_colon_yaml,
                               "expected ':' after YAML map key");
      }
      auto parsed_key = parse_yaml_map_key<key_t>(*kt, key_off);
      if (!parsed_key) return unexpected<error>(std::move(parsed_key).error());
      mapped_t mv{};
      if (auto vr = read_yaml_after_colon_or_dash(st, mv, opts, depth + 1,
                                                  block_indent);
          !vr) {
        return vr;
      }
      val.insert_or_assign(std::move(*parsed_key), std::move(mv));
    }
    if (!st.at_eof && st.indent > block_indent) {
      return st.cur.make_err(errc::invalid_indentation,
                             "unexpected extra indentation in YAML mapping");
    }
    return {};
  }
  else if constexpr (refl::reflectable<U>) {
    if (st.cur.peek() == '{') {
      return read_yaml_inline_value(st, val, opts, depth);
    }
    constexpr size_t N = refl::meta<U>::count;
    constexpr bool has_req = [&]<size_t... Is>(std::index_sequence<Is...>) {
      return (false || ... ||
              refl::meta<U>::template field_info<Is>::is_required);
    }(std::make_index_sequence<N>{});
    std::array<bool, (N > 0 ? N : 1)> seen{};
    [[maybe_unused]] const size_t obj_off = st.cur.offset();
    size_t hint_idx = 0;

    while (!st.at_eof && st.indent == block_indent && !is_seq_bullet(st.cur)) {
      const size_t key_off = st.cur.offset();
      auto kt = read_scalar_token(st.cur, false, true);
      if (!kt) return unexpected<error>(std::move(kt).error());
      skip_hspace(st.cur);
      if (!st.cur.consume(':')) {
        return st.cur.make_err(errc::expected_colon_yaml,
                               "expected ':' after YAML key");
      }

      if constexpr (N == 0) {
        if (!opts.allow_unknown_fields) {
          return make_error(errc::unknown_field, key_off,
                            "unknown field in YAML");
        }
        if (auto sk = skip_unknown_yaml_after_colon(st, block_indent, depth,
                                                    opts.max_depth);
            !sk) {
          return sk;
        }
      }
      else {
        auto dr = refl::dispatch_by_name_with_hint(
            val, kt->str(), hint_idx,
            [&](auto& field, auto info) -> expected<void, error> {
              if constexpr (has_req) {
                seen[decltype(info)::index] = true;
              }
              return read_yaml_after_colon_or_dash(st, field, opts, depth + 1,
                                                   block_indent);
            });
        if (!dr) return unexpected<error>(std::move(dr).error());
        if (!*dr) {
          if (!opts.allow_unknown_fields) {
            return make_error(errc::unknown_field, key_off,
                              "unknown field in YAML");
          }
          if (auto sk = skip_unknown_yaml_after_colon(st, block_indent, depth,
                                                      opts.max_depth);
              !sk) {
            return sk;
          }
        }
      }
    }

    if (!st.at_eof && st.indent > block_indent) {
      return st.cur.make_err(errc::invalid_indentation,
                             "unexpected extra indentation in YAML mapping");
    }

    if constexpr (has_req) {
      expected<void, error> req_status{};
      [&]<size_t... Is>(std::index_sequence<Is...>) {
        auto chk = [&](auto idx_c) -> bool {
          constexpr size_t I = decltype(idx_c)::value;
          if constexpr (refl::meta<U>::template field_info<I>::is_required) {
            if (!seen[I]) {
              req_status = make_error(
                  errc::missing_required_field, obj_off,
                  refl::meta<U>::template field_info<I>::name);
              return false;
            }
          }
          return true;
        };
        (chk(std::integral_constant<size_t, Is>{}) && ...);
      }(std::make_index_sequence<N>{});
      if (!req_status) return req_status;
    }
    return {};
  }
  else {
    return read_yaml_inline_value(st, val, opts, depth);
  }
}

}  // namespace iguana::yaml::detail
