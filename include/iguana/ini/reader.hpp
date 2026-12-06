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
#include "iguana/ini/options.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"

namespace iguana::ini::detail {

[[nodiscard]] constexpr bool eq_icase(std::string_view a,
                                      std::string_view b) noexcept {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    char ca = a[i];
    char cb = b[i];
    if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
    if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
    if (ca != cb) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] constexpr bool key_equal(std::string_view a, std::string_view b,
                                       bool case_insensitive) noexcept {
  return case_insensitive ? eq_icase(a, b) : (a == b);
}

struct ini_value {
  std::string_view slice{};
  std::string owned{};
  bool has_owned{false};
  bool quoted{false};
  size_t offset{0};
  size_t raw_len{0};

  [[nodiscard]] std::string_view str() const noexcept {
    return has_owned ? std::string_view(owned) : slice;
  }
};

struct ini_entry {
  std::string_view key{};
  size_t key_offset{0};
  std::vector<ini_value> values{};
};

struct ini_child;

struct ini_section {
  size_t offset{0};
  std::vector<ini_entry> entries{};
  std::vector<ini_child> children;

  ini_section();
  ~ini_section();
  ini_section(const ini_section&);
  ini_section(ini_section&&);
  ini_section& operator=(const ini_section&);
  ini_section& operator=(ini_section&&);

  [[nodiscard]] ini_entry* find_entry(std::string_view key,
                                      bool case_insensitive) noexcept;
  [[nodiscard]] const ini_entry* find_entry(
      std::string_view key, bool case_insensitive) const noexcept;
  [[nodiscard]] ini_child* find_child(std::string_view name,
                                      bool case_insensitive) noexcept;
  [[nodiscard]] const ini_child* find_child(
      std::string_view name, bool case_insensitive) const noexcept;
};

struct ini_child {
  std::string_view name{};
  size_t offset{0};
  ini_section section{};
};

inline ini_section::ini_section() = default;
inline ini_section::~ini_section() = default;
inline ini_section::ini_section(const ini_section&) = default;
inline ini_section::ini_section(ini_section&&) = default;
inline ini_section& ini_section::operator=(const ini_section&) = default;
inline ini_section& ini_section::operator=(ini_section&&) = default;

inline ini_entry* ini_section::find_entry(std::string_view key,
                                          bool case_insensitive) noexcept {
  for (auto& e : entries) {
    if (key_equal(e.key, key, case_insensitive)) {
      return &e;
    }
  }
  return nullptr;
}

inline const ini_entry* ini_section::find_entry(
    std::string_view key, bool case_insensitive) const noexcept {
  for (const auto& e : entries) {
    if (key_equal(e.key, key, case_insensitive)) {
      return &e;
    }
  }
  return nullptr;
}

inline ini_child* ini_section::find_child(std::string_view name,
                                          bool case_insensitive) noexcept {
  for (auto& c : children) {
    if (key_equal(c.name, name, case_insensitive)) {
      return &c;
    }
  }
  return nullptr;
}

inline const ini_child* ini_section::find_child(
    std::string_view name, bool case_insensitive) const noexcept {
  for (const auto& c : children) {
    if (key_equal(c.name, name, case_insensitive)) {
      return &c;
    }
  }
  return nullptr;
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
  if (cur.peek() == '\r') {
    cur.advance();
    if (cur.peek() == '\n') {
      cur.advance();
    }
  }
  else if (cur.peek() == '\n') {
    cur.advance();
  }
}

[[nodiscard]] inline bool is_eol_or_eof(const codec::text_cursor& cur) noexcept {
  return cur.eof() || cur.peek() == '\r' || cur.peek() == '\n';
}

[[nodiscard]] constexpr std::string_view trim_hspace(
    std::string_view sv) noexcept {
  while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
    sv.remove_prefix(1);
  }
  while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) {
    sv.remove_suffix(1);
  }
  return sv;
}

[[nodiscard]] inline expected<void, error> parse_ini_double_quoted(
    codec::text_cursor& cur, ini_value& out) {
  out = {};
  out.offset = cur.offset();
  out.quoted = true;
  cur.advance();  // '"'
  const char* run_start = cur.cur();
  while (!cur.eof()) {
    const char c = cur.peek();
    if (c == '"') {
      if (out.has_owned) {
        out.owned.append(cur.view_from(run_start));
      }
      else {
        out.slice = cur.view_from(run_start);
      }
      cur.advance();
      out.raw_len = cur.offset() - out.offset;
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
                            "unterminated escape in INI string");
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
        case 'u': {
          const char* p = cur.cur();
          auto ur = iguana::detail::decode_unicode_escape(
              p, cur.end(), cur.begin(), out.owned);
          cur.set_cur(p);
          if (!ur) {
            return unexpected<error>(std::move(ur).error());
          }
          break;
        }
        default:
          return cur.make_err(errc::invalid_escape,
                              "invalid escape sequence in INI string");
      }
      run_start = cur.cur();
      continue;
    }
    if (c == '\r' || c == '\n') {
      return cur.make_err(errc::unterminated_quote,
                          "unterminated double-quoted INI string");
    }
    cur.advance();
  }
  return make_error(errc::unterminated_quote, out.offset,
                    "unterminated double-quoted INI string");
}

[[nodiscard]] inline expected<void, error> parse_ini_single_quoted(
    codec::text_cursor& cur, ini_value& out) {
  out = {};
  out.offset = cur.offset();
  out.quoted = true;
  cur.advance();  // '\''
  const char* start = cur.cur();
  while (!cur.eof()) {
    const char c = cur.peek();
    if (c == '\'') {
      out.slice = cur.view_from(start);
      cur.advance();
      out.raw_len = cur.offset() - out.offset;
      return {};
    }
    if (c == '\r' || c == '\n') {
      return cur.make_err(errc::unterminated_quote,
                          "unterminated single-quoted INI string");
    }
    cur.advance();
  }
  return make_error(errc::unterminated_quote, out.offset,
                    "unterminated single-quoted INI string");
}

[[nodiscard]] inline expected<void, error> parse_ini_line_value(
    codec::text_cursor& cur, const read_options& opts, ini_value& out) {
  const char* val_start = cur.cur();
  const size_t val_off = cur.offset();

  if (cur.peek() == '"' || cur.peek() == '\'') {
    expected<void, error> qr =
        (cur.peek() == '"') ? parse_ini_double_quoted(cur, out)
                            : parse_ini_single_quoted(cur, out);
    if (!qr) {
      return qr;
    }
    skip_hspace(cur);
    if (opts.allow_inline_comments && (cur.peek() == ';' || cur.peek() == '#')) {
      skip_to_eol(cur);
    }
    if (is_eol_or_eof(cur)) {
      consume_eol(cur);
      return {};
    }
    if (cur.peek() == opts.array_delimiter) {
      // Quoted element followed by array delimiter, e.g. "a, b", c
      cur.restore(val_start);
    }
    else {
      return cur.make_err(errc::trailing_characters,
                          "unexpected trailing characters after quoted INI value");
    }
  }

  out = {};
  out.offset = val_off;
  bool in_dq = false;
  bool in_sq = false;
  while (!is_eol_or_eof(cur)) {
    const char ch = cur.peek();
    if (in_dq) {
      if (ch == '\\' && cur.remaining() >= 2 && cur.peek(1) != '\r' &&
          cur.peek(1) != '\n') {
        cur.advance(2);
        continue;
      }
      if (ch == '"') {
        in_dq = false;
      }
      cur.advance();
      continue;
    }
    if (in_sq) {
      if (ch == '\'') {
        in_sq = false;
      }
      cur.advance();
      continue;
    }
    if (ch == '"') {
      in_dq = true;
      cur.advance();
      continue;
    }
    if (ch == '\'') {
      in_sq = true;
      cur.advance();
      continue;
    }
    if (opts.allow_inline_comments && (ch == ';' || ch == '#')) {
      break;
    }
    cur.advance();
  }
  if (in_dq || in_sq) {
    return cur.make_err(errc::unterminated_quote,
                        "unterminated quote in INI value");
  }
  std::string_view raw = cur.view_from(val_start);
  raw = trim_hspace(raw);
  out.slice = raw;
  out.raw_len = raw.size();
  skip_to_eol(cur);
  consume_eol(cur);
  return {};
}

[[nodiscard]] inline expected<ini_section, error> parse_ini_document(
    std::string_view input, const read_options& opts) {
  const char* orig_begin = input.data();
  const char* cur_ptr = orig_begin;
  const char* orig_end = orig_begin + input.size();

  if (input.size() >= 3 && static_cast<unsigned char>(input[0]) == 0xEF &&
      static_cast<unsigned char>(input[1]) == 0xBB &&
      static_cast<unsigned char>(input[2]) == 0xBF) {
    cur_ptr += 3;
  }

  codec::text_cursor cur(orig_begin, cur_ptr, orig_end);
  ini_section root{};
  root.offset = cur.offset();
  ini_section* active = &root;

  while (!cur.eof()) {
    skip_hspace(cur);
    if (is_eol_or_eof(cur)) {
      consume_eol(cur);
      continue;
    }
    const char c = cur.peek();
    if (c == ';' || c == '#') {
      skip_to_eol(cur);
      consume_eol(cur);
      continue;
    }

    if (c == '[') {
      const size_t hdr_off = cur.offset();
      cur.advance();
      const char* sec_start = cur.cur();
      while (!is_eol_or_eof(cur) && cur.peek() != ']') {
        cur.advance();
      }
      const std::string_view full_name = cur.view_from(sec_start);
      if (!cur.consume(']')) {
        return make_error(errc::invalid_table_header, hdr_off,
                          "unterminated INI section header");
      }
      skip_hspace(cur);
      if (opts.allow_inline_comments &&
          (cur.peek() == ';' || cur.peek() == '#')) {
        skip_to_eol(cur);
      }
      if (!is_eol_or_eof(cur)) {
        return cur.make_err(errc::trailing_characters,
                            "unexpected trailing characters after INI section");
      }
      consume_eol(cur);

      if (trim_hspace(full_name).empty()) {
        return make_error(errc::invalid_table_header, hdr_off,
                          "empty INI section header");
      }

      ini_section* target = &root;
      uint32_t depth = 0;
      size_t pos = 0;
      while (true) {
        ++depth;
        if (depth > opts.max_depth) {
          return make_error(errc::max_depth_exceeded, hdr_off,
                            "INI section nesting exceeds max_depth");
        }
        const size_t next_sep = full_name.find(opts.section_separator, pos);
        const std::string_view seg = trim_hspace(
            next_sep == std::string_view::npos
                ? full_name.substr(pos)
                : full_name.substr(pos, next_sep - pos));
        if (seg.empty()) {
          return make_error(errc::invalid_table_header, hdr_off,
                            "empty segment in INI section header");
        }
        ini_child* existing =
            target->find_child(seg, opts.case_insensitive_keys);
        if (!existing) {
          ini_child ch;
          ch.name = seg;
          ch.offset = hdr_off;
          ch.section.offset = hdr_off;
          target->children.push_back(std::move(ch));
          target = &target->children.back().section;
        }
        else {
          target = &existing->section;
        }
        if (next_sep == std::string_view::npos) {
          break;
        }
        pos = next_sep + 1;
      }
      active = target;
      continue;
    }

    const size_t key_off = cur.offset();
    const char* key_start = cur.cur();
    while (!is_eol_or_eof(cur)) {
      const char kc = cur.peek();
      if (kc == '=' || (opts.allow_colon_delimiter && kc == ':')) {
        break;
      }
      cur.advance();
    }
    if (is_eol_or_eof(cur)) {
      return cur.make_err(errc::expected_equals, "expected '=' after INI key");
    }
    const std::string_view key = trim_hspace(cur.view_from(key_start));
    if (key.empty()) {
      return make_error(errc::invalid_key, key_off, "empty INI key");
    }
    cur.advance();  // '=' or ':'
    skip_hspace(cur);

    ini_value val;
    if (auto vr = parse_ini_line_value(cur, opts, val); !vr) {
      return unexpected<error>(std::move(vr).error());
    }
    if (auto* existing = active->find_entry(key, opts.case_insensitive_keys)) {
      existing->values.push_back(std::move(val));
    }
    else {
      ini_entry entry;
      entry.key = key;
      entry.key_offset = key_off;
      entry.values.push_back(std::move(val));
      active->entries.push_back(std::move(entry));
    }
  }

  return root;
}

[[nodiscard]] inline expected<void, error> split_ini_array(
    const char* doc_begin, const ini_value& v, char delim,
    std::vector<ini_value>& out) {
  out.clear();
  if (v.quoted) {
    out.push_back(v);
    return {};
  }
  const std::string_view raw = v.str();
  if (raw.empty()) {
    return {};
  }
  codec::text_cursor cur(doc_begin, raw.data(), raw.data() + raw.size());
  while (!cur.eof()) {
    skip_hspace(cur);
    if (cur.eof()) {
      break;
    }
    ini_value elem;
    if (cur.peek() == '"' || cur.peek() == '\'') {
      auto qr = (cur.peek() == '"') ? parse_ini_double_quoted(cur, elem)
                                    : parse_ini_single_quoted(cur, elem);
      if (!qr) {
        return qr;
      }
      skip_hspace(cur);
      if (!cur.eof() && !cur.consume(delim)) {
        return cur.make_err(errc::trailing_characters,
                            "expected array delimiter in INI list");
      }
      if (cur.eof() && cur.cur() > raw.data() && cur.cur()[-1] == delim) {
        return cur.make_err(errc::trailing_characters,
                            "trailing delimiter in INI list");
      }
    }
    else {
      const size_t elem_off = cur.offset();
      const char* start = cur.cur();
      while (!cur.eof() && cur.peek() != delim) {
        cur.advance();
      }
      const std::string_view item_sv = trim_hspace(cur.view_from(start));
      if (item_sv.empty()) {
        return make_error(errc::invalid_scalar, elem_off,
                          "empty unquoted element in INI list");
      }
      elem.slice = item_sv;
      elem.offset = elem_off;
      elem.raw_len = item_sv.size();
      if (cur.consume(delim) && cur.eof()) {
        return cur.make_err(errc::trailing_characters,
                            "trailing delimiter in INI list");
      }
    }
    out.push_back(std::move(elem));
  }
  return {};
}

[[nodiscard]] constexpr bool is_fatal_ini_variant_err(errc c) noexcept {
  return c == errc::max_depth_exceeded || c == errc::invalid_escape ||
         c == errc::invalid_unicode_escape || c == errc::duplicate_key ||
         c == errc::unsupported_type;
}

template <typename K>
[[nodiscard]] inline expected<K, error> parse_ini_map_key(std::string_view sv,
                                                          size_t off) {
  using U = std::remove_cvref_t<K>;
  if constexpr (string_type<U>) {
    return U(sv);
  }
  else if constexpr (string_view_type<U>) {
    return U(sv);
  }
  else if constexpr (bool_type<U>) {
    if (eq_icase(sv, "true") || eq_icase(sv, "yes") || eq_icase(sv, "on") ||
        sv == "1") {
      return true;
    }
    if (eq_icase(sv, "false") || eq_icase(sv, "no") || eq_icase(sv, "off") ||
        sv == "0") {
      return false;
    }
    return make_error(errc::expected_boolean, off,
                      "invalid boolean INI map key");
  }
  else if constexpr (arithmetic_type<U>) {
    U key_val{};
    auto r = iguana::detail::from_chars_exact(sv, key_val, off);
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
    auto r = iguana::detail::from_chars_exact(sv, raw, off);
    if (!r) {
      return make_error(errc::invalid_argument, off,
                        "unknown enum INI map key");
    }
    return static_cast<U>(raw);
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported INI map key type");
    return make_error(errc::unsupported_type, off, "unsupported INI map key");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> bind_ini_scalar(const char* doc_begin,
                                                    const ini_value& v,
                                                    T& val,
                                                    const read_options& opts);

template <typename T>
[[nodiscard]] expected<void, error> bind_ini_entry(const char* doc_begin,
                                                   const ini_entry& entry,
                                                   T& val,
                                                   const read_options& opts,
                                                   uint32_t depth);

template <typename T>
[[nodiscard]] expected<void, error> bind_ini_section(const char* doc_begin,
                                                     const ini_section& sec,
                                                     T& val,
                                                     const read_options& opts,
                                                     uint32_t depth);

template <typename T>
[[nodiscard]] expected<void, error> bind_ini_struct_seq(const char* doc_begin,
                                                        const ini_section& sec,
                                                        T& val,
                                                        const read_options& opts,
                                                        uint32_t depth);

template <typename T>
[[nodiscard]] expected<void, error> bind_ini_child(const char* doc_begin,
                                                   const ini_child& ch,
                                                   T& val,
                                                   const read_options& opts,
                                                   uint32_t depth);

template <typename T>
[[nodiscard]] expected<void, error> bind_ini_scalar(const char* doc_begin,
                                                    const ini_value& v,
                                                    T& val,
                                                    const read_options& opts) {
  using U = std::remove_cvref_t<T>;
  const std::string_view sv = v.str();

  if constexpr (codec::has_custom_reader<U, format, codec::text_cursor,
                                         read_options>) {
    codec::text_cursor sub_cur(doc_begin, doc_begin + v.offset,
                               doc_begin + v.offset + v.raw_len);
    return codec::invoke_custom_reader<format>(val, sub_cur, opts);
  }
  else if constexpr (std::same_as<U, std::nullptr_t>) {
    return make_error(errc::type_mismatch, v.offset,
                      "INI does not support std::nullptr_t");
  }
  else if constexpr (bool_type<U>) {
    if (v.quoted) {
      return make_error(errc::expected_boolean, v.offset,
                        "expected unquoted INI boolean");
    }
    if (eq_icase(sv, "true") || eq_icase(sv, "yes") || eq_icase(sv, "on") ||
        sv == "1") {
      val = true;
      return {};
    }
    if (eq_icase(sv, "false") || eq_icase(sv, "no") || eq_icase(sv, "off") ||
        sv == "0") {
      val = false;
      return {};
    }
    return make_error(errc::expected_boolean, v.offset,
                      "invalid INI boolean value");
  }
  else if constexpr (std::same_as<U, char>) {
    if (sv.size() != 1u) {
      return make_error(errc::type_mismatch, v.offset,
                        "expected single character for char");
    }
    val = sv[0];
    return {};
  }
  else if constexpr (integral_type<U>) {
    if (v.quoted) {
      return make_error(errc::type_mismatch, v.offset,
                        "expected unquoted INI integer");
    }
    return iguana::detail::from_chars_exact(sv, val, v.offset);
  }
  else if constexpr (floating_type<U>) {
    if (v.quoted) {
      return make_error(errc::type_mismatch, v.offset,
                        "expected unquoted INI float");
    }
    if (eq_icase(sv, "nan")) {
      val = std::numeric_limits<U>::quiet_NaN();
      return {};
    }
    if (eq_icase(sv, "inf") || eq_icase(sv, "+inf")) {
      val = std::numeric_limits<U>::infinity();
      return {};
    }
    if (eq_icase(sv, "-inf")) {
      val = -std::numeric_limits<U>::infinity();
      return {};
    }
    return iguana::detail::from_chars_exact(sv, val, v.offset);
  }
  else if constexpr (enum_type<U>) {
    if (auto e = refl::name_to_enum<U>(sv)) {
      val = *e;
      return {};
    }
    if (!v.quoted) {
      std::underlying_type_t<U> raw{};
      if (auto r = iguana::detail::from_chars_exact(sv, raw, v.offset); r) {
        val = static_cast<U>(raw);
        return {};
      }
    }
    return make_error(errc::invalid_argument, v.offset,
                      "unknown enum value in INI");
  }
  else if constexpr (string_type<U>) {
    val.assign(sv);
    return {};
  }
  else if constexpr (string_view_type<U>) {
    if (v.has_owned) {
      return make_error(
          errc::invalid_escape, v.offset,
          "cannot borrow escaped INI string into std::string_view");
    }
    val = sv;
    return {};
  }
  else if constexpr (optional_type<U>) {
    if (!v.quoted && sv.empty()) {
      val.reset();
      return {};
    }
    if (!val.has_value()) {
      val.emplace();
    }
    return bind_ini_scalar(doc_begin, v, *val, opts);
  }
  else if constexpr (unique_ptr_type<U>) {
    if (!v.quoted && sv.empty()) {
      val.reset();
      return {};
    }
    if (!val) {
      val = std::make_unique<typename U::element_type>();
    }
    return bind_ini_scalar(doc_begin, v, *val, opts);
  }
  else if constexpr (shared_ptr_type<U>) {
    if (!v.quoted && sv.empty()) {
      val.reset();
      return {};
    }
    if (!val) {
      val = std::make_shared<typename U::element_type>();
    }
    return bind_ini_scalar(doc_begin, v, *val, opts);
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
          if (!v.quoted && sv.empty()) {
            val.template emplace<I>();
            matched = true;
            return true;
          }
          return false;
        }
        else if constexpr (sequence_container<alt_t> || set_container<alt_t> ||
                           fixed_array_type<alt_t> || pair_type<alt_t> ||
                           tuple_type<alt_t> || map_container<alt_t> ||
                           refl::reflectable<alt_t>) {
          return false;
        }
        else {
          alt_t cand{};
          auto r = bind_ini_scalar(doc_begin, v, cand, opts);
          if (r.has_value()) {
            val.template emplace<I>(std::move(cand));
            matched = true;
            return true;
          }
          if (is_fatal_ini_variant_err(r.error().code)) {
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
      return make_error(errc::type_mismatch, v.offset,
                        "no variant alternative matched INI value");
    }
    return {};
  }
  else {
    return make_error(errc::unsupported_type, v.offset,
                      "nested arrays or structs cannot appear in INI scalar list");
  }
}

[[nodiscard]] inline expected<void, error> collect_entry_list(
    const char* doc_begin, const ini_entry& entry, const read_options& opts,
    std::vector<ini_value>& items) {
  if (entry.values.size() > 1u) {
    items = entry.values;
    return {};
  }
  if (entry.values.empty()) {
    items.clear();
    return {};
  }
  return split_ini_array(doc_begin, entry.values[0], opts.array_delimiter,
                         items);
}

template <typename T>
[[nodiscard]] expected<void, error> bind_ini_entry(const char* doc_begin,
                                                   const ini_entry& entry,
                                                   T& val,
                                                   const read_options& opts,
                                                   uint32_t depth) {
  if (depth > opts.max_depth) {
    return make_error(errc::max_depth_exceeded, entry.key_offset,
                      "maximum INI nesting depth exceeded");
  }
  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_reader<U, format, codec::text_cursor,
                                         read_options>) {
    if (entry.values.size() > 1u && !opts.allow_duplicate_keys) {
      return make_error(errc::duplicate_key, entry.values[1].offset,
                        "duplicate INI key");
    }
    const auto& v = entry.values.back();
    codec::text_cursor sub_cur(doc_begin, doc_begin + v.offset,
                               doc_begin + v.offset + v.raw_len);
    return codec::invoke_custom_reader<format>(val, sub_cur, opts);
  }
  else if constexpr (optional_type<U>) {
    if (entry.values.size() == 1u && !entry.values[0].quoted &&
        entry.values[0].str().empty()) {
      val.reset();
      return {};
    }
    if (!val.has_value()) {
      val.emplace();
    }
    return bind_ini_entry(doc_begin, entry, *val, opts, depth);
  }
  else if constexpr (unique_ptr_type<U>) {
    if (entry.values.size() == 1u && !entry.values[0].quoted &&
        entry.values[0].str().empty()) {
      val.reset();
      return {};
    }
    if (!val) {
      val = std::make_unique<typename U::element_type>();
    }
    return bind_ini_entry(doc_begin, entry, *val, opts, depth);
  }
  else if constexpr (shared_ptr_type<U>) {
    if (entry.values.size() == 1u && !entry.values[0].quoted &&
        entry.values[0].str().empty()) {
      val.reset();
      return {};
    }
    if (!val) {
      val = std::make_shared<typename U::element_type>();
    }
    return bind_ini_entry(doc_begin, entry, *val, opts, depth);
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
          if (entry.values.size() == 1u && !entry.values[0].quoted &&
              entry.values[0].str().empty()) {
            val.template emplace<I>();
            matched = true;
            return true;
          }
          return false;
        }
        else {
          alt_t cand{};
          auto r = bind_ini_entry(doc_begin, entry, cand, opts, depth);
          if (r.has_value()) {
            val.template emplace<I>(std::move(cand));
            matched = true;
            return true;
          }
          if (is_fatal_ini_variant_err(r.error().code)) {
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
      return make_error(errc::type_mismatch, entry.key_offset,
                        "no variant alternative matched INI entry");
    }
    return {};
  }
  else if constexpr (sequence_container<U> || set_container<U>) {
    std::vector<ini_value> items;
    if (auto sr = collect_entry_list(doc_begin, entry, opts, items); !sr) {
      return sr;
    }
    val.clear();
    for (const auto& iv : items) {
      if constexpr (std::same_as<U, std::vector<bool>>) {
        bool item{};
        if (auto r = bind_ini_scalar(doc_begin, iv, item, opts); !r) {
          return r;
        }
        val.push_back(item);
      }
      else {
        typename U::value_type item{};
        if (auto r = bind_ini_scalar(doc_begin, iv, item, opts); !r) {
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
      return make_error(errc::unsupported_type, entry.key_offset,
                        "cannot deserialize into span of const elements");
    }
    else {
      std::vector<ini_value> items;
      if (auto sr = collect_entry_list(doc_begin, entry, opts, items); !sr) {
        return sr;
      }
      const size_t cap = std::size(val);
      if (items.size() != cap) {
        return make_error(errc::type_mismatch, entry.key_offset,
                          "INI list length does not match fixed array size");
      }
      for (size_t i = 0; i < cap; ++i) {
        if (auto r = bind_ini_scalar(doc_begin, items[i], val[i], opts); !r) {
          return r;
        }
      }
      return {};
    }
  }
  else if constexpr (pair_type<U>) {
    std::vector<ini_value> items;
    if (auto sr = collect_entry_list(doc_begin, entry, opts, items); !sr) {
      return sr;
    }
    if (items.size() != 2u) {
      return make_error(errc::type_mismatch, entry.key_offset,
                        "expected 2-element INI list for std::pair");
    }
    if (auto r = bind_ini_scalar(doc_begin, items[0], val.first, opts); !r) {
      return r;
    }
    return bind_ini_scalar(doc_begin, items[1], val.second, opts);
  }
  else if constexpr (tuple_type<U>) {
    std::vector<ini_value> items;
    if (auto sr = collect_entry_list(doc_begin, entry, opts, items); !sr) {
      return sr;
    }
    constexpr size_t N = std::tuple_size_v<U>;
    if (items.size() != N) {
      return make_error(errc::type_mismatch, entry.key_offset,
                        "INI list length does not match std::tuple size");
    }
    expected<void, error> status{};
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto step = [&](auto idx_c) -> bool {
        constexpr size_t I = decltype(idx_c)::value;
        auto r =
            bind_ini_scalar(doc_begin, items[I], std::get<I>(val), opts);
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
  else if constexpr (map_container<U> ||
                     (refl::reflectable<U> &&
                      !std::same_as<U, std::monostate>)) {
    return make_error(errc::type_mismatch, entry.key_offset,
                      "expected INI section rather than key-value entry");
  }
  else {
    if (entry.values.size() > 1u && !opts.allow_duplicate_keys) {
      return make_error(errc::duplicate_key, entry.values[1].offset,
                        "duplicate INI key");
    }
    return bind_ini_scalar(doc_begin, entry.values.back(), val, opts);
  }
}

template <typename T>
struct unwrap_read_elem {
  using type = std::remove_cvref_t<T>;
};

template <typename T>
  requires smart_ptr_type<T>
struct unwrap_read_elem<T> {
  using type = typename unwrap_read_elem<
      typename std::remove_cvref_t<T>::element_type>::type;
};

template <typename T>
struct unwrap_read_elem<std::optional<T>> {
  using type = typename unwrap_read_elem<T>::type;
};

template <typename E>
consteval bool is_read_table_like() noexcept {
  using U = typename unwrap_read_elem<E>::type;
  return !codec::has_custom_reader<U, format, codec::text_cursor,
                                   read_options> &&
         !std::same_as<U, std::monostate> &&
         (refl::reflectable<U> || map_container<U>);
}

template <typename T>
[[nodiscard]] expected<void, error> bind_ini_struct_seq(const char* doc_begin,
                                                        const ini_section& sec,
                                                        T& val,
                                                        const read_options& opts,
                                                        uint32_t depth) {
  if (!sec.entries.empty()) {
    return make_error(errc::type_mismatch, sec.entries[0].key_offset,
                      "expected indexed subsections for struct sequence");
  }
  struct indexed_sec {
    size_t idx;
    const ini_section* sec;
  };
  std::vector<indexed_sec> ordered;
  ordered.reserve(sec.children.size());
  for (const auto& ch : sec.children) {
    size_t idx = 0;
    if (auto r = iguana::detail::from_chars_exact(ch.name, idx, ch.offset);
        !r) {
      return make_error(errc::type_mismatch, ch.offset,
                        "expected numeric subsection index in INI");
    }
    ordered.push_back({idx, &ch.section});
  }
  std::sort(ordered.begin(), ordered.end(),
            [](const indexed_sec& a, const indexed_sec& b) {
              return a.idx < b.idx;
            });

  using U = std::remove_cvref_t<T>;
  if constexpr (sequence_container<U> || set_container<U>) {
    val.clear();
    for (const auto& item_sec : ordered) {
      typename U::value_type item{};
      if (auto r = bind_ini_section(doc_begin, *item_sec.sec, item, opts,
                                    depth + 1);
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
      return make_error(errc::unsupported_type, sec.offset,
                        "cannot deserialize into span of const elements");
    }
    else {
      const size_t cap = std::size(val);
      if (ordered.size() != cap) {
        return make_error(errc::type_mismatch, sec.offset,
                          "INI subsection count does not match fixed array size");
      }
      for (size_t i = 0; i < cap; ++i) {
        if (auto r = bind_ini_section(doc_begin, *ordered[i].sec, val[i], opts,
                                      depth + 1);
            !r) {
          return r;
        }
      }
      return {};
    }
  }
  else {
    return make_error(errc::type_mismatch, sec.offset,
                      "expected sequence target for INI indexed subsections");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> bind_ini_child(const char* doc_begin,
                                                   const ini_child& ch,
                                                   T& val,
                                                   const read_options& opts,
                                                   uint32_t depth) {
  if (depth > opts.max_depth) {
    return make_error(errc::max_depth_exceeded, ch.offset,
                      "maximum INI nesting depth exceeded");
  }
  using U = std::remove_cvref_t<T>;
  if constexpr (optional_type<U>) {
    if (!val.has_value()) {
      val.emplace();
    }
    return bind_ini_child(doc_begin, ch, *val, opts, depth);
  }
  else if constexpr (unique_ptr_type<U>) {
    if (!val) {
      val = std::make_unique<typename U::element_type>();
    }
    return bind_ini_child(doc_begin, ch, *val, opts, depth);
  }
  else if constexpr (shared_ptr_type<U>) {
    if (!val) {
      val = std::make_shared<typename U::element_type>();
    }
    return bind_ini_child(doc_begin, ch, *val, opts, depth);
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
          auto r = bind_ini_child(doc_begin, ch, cand, opts, depth);
          if (r.has_value()) {
            val.template emplace<I>(std::move(cand));
            matched = true;
            return true;
          }
          if (is_fatal_ini_variant_err(r.error().code)) {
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
      return make_error(errc::type_mismatch, ch.offset,
                        "no variant alternative matched INI section");
    }
    return {};
  }
  else if constexpr ((refl::reflectable<U> &&
                      !std::same_as<U, std::monostate>) ||
                     map_container<U>) {
    return bind_ini_section(doc_begin, ch.section, val, opts, depth);
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U>) {
    if constexpr (!std::same_as<U, std::vector<bool>>) {
      using elem_t = std::remove_cvref_t<decltype(*std::begin(val))>;
      if constexpr (is_read_table_like<elem_t>()) {
        return bind_ini_struct_seq(doc_begin, ch.section, val, opts, depth);
      }
      else {
        return make_error(errc::type_mismatch, ch.offset,
                          "unexpected INI section for scalar field");
      }
    }
    else {
      return make_error(errc::type_mismatch, ch.offset,
                        "unexpected INI section for vector<bool>");
    }
  }
  else {
    return make_error(errc::type_mismatch, ch.offset,
                      "unexpected INI section for scalar field");
  }
}

template <typename Obj, typename Fn>
[[nodiscard]] inline expected<bool, error> dispatch_by_name_icase(
    Obj& obj, std::string_view key, Fn&& fn) {
  using U = std::remove_cvref_t<Obj>;
  if constexpr (refl::meta<U>::count == 0) {
    return false;
  }
  else {
    bool found = false;
    expected<void, error> status{};
    refl::for_each_field(obj, [&](auto& field, auto info) -> bool {
      if (eq_icase(info.name, key)) {
        found = true;
        status = fn(field, info);
        return false;
      }
      return true;
    });
    if (!status) {
      return unexpected<error>(std::move(status).error());
    }
    return found;
  }
}

template <typename T>
[[nodiscard]] expected<void, error> bind_ini_section(const char* doc_begin,
                                                     const ini_section& sec,
                                                     T& val,
                                                     const read_options& opts,
                                                     uint32_t depth) {
  if (depth > opts.max_depth) {
    return make_error(errc::max_depth_exceeded, sec.offset,
                      "maximum INI nesting depth exceeded");
  }
  using U = std::remove_cvref_t<T>;

  if constexpr (map_container<U>) {
    val.clear();
    using key_t = typename U::key_type;
    using mapped_t = typename U::mapped_type;
    using unwrapped_m = typename unwrap_read_elem<mapped_t>::type;
    constexpr bool mapped_is_table =
        !codec::has_custom_reader<unwrapped_m, format, codec::text_cursor,
                                  read_options> &&
        !std::same_as<unwrapped_m, std::monostate> &&
        (refl::reflectable<unwrapped_m> || map_container<unwrapped_m>);

    if constexpr (variant_type<mapped_t>) {
      for (const auto& entry : sec.entries) {
        auto pk = parse_ini_map_key<key_t>(entry.key, entry.key_offset);
        if (!pk) {
          return unexpected<error>(std::move(pk).error());
        }
        mapped_t mv{};
        if (auto r = bind_ini_entry(doc_begin, entry, mv, opts, depth + 1);
            !r) {
          return r;
        }
        val.insert_or_assign(std::move(*pk), std::move(mv));
      }
      for (const auto& ch : sec.children) {
        auto pk = parse_ini_map_key<key_t>(ch.name, ch.offset);
        if (!pk) {
          return unexpected<error>(std::move(pk).error());
        }
        mapped_t mv{};
        if (auto r = bind_ini_child(doc_begin, ch, mv, opts, depth + 1); !r) {
          return r;
        }
        val.insert_or_assign(std::move(*pk), std::move(mv));
      }
      return {};
    }
    else if constexpr (mapped_is_table) {
      if (!sec.entries.empty()) {
        return make_error(errc::type_mismatch, sec.entries[0].key_offset,
                          "expected INI subsection for table-valued map");
      }
      for (const auto& ch : sec.children) {
        auto pk = parse_ini_map_key<key_t>(ch.name, ch.offset);
        if (!pk) {
          return unexpected<error>(std::move(pk).error());
        }
        mapped_t mv{};
        if (auto r = bind_ini_child(doc_begin, ch, mv, opts, depth + 1); !r) {
          return r;
        }
        val.insert_or_assign(std::move(*pk), std::move(mv));
      }
      return {};
    }
    else {
      if (!sec.children.empty()) {
        return make_error(errc::type_mismatch, sec.children[0].offset,
                          "unexpected INI subsection for scalar-valued map");
      }
      for (const auto& entry : sec.entries) {
        auto pk = parse_ini_map_key<key_t>(entry.key, entry.key_offset);
        if (!pk) {
          return unexpected<error>(std::move(pk).error());
        }
        mapped_t mv{};
        if (auto r = bind_ini_entry(doc_begin, entry, mv, opts, depth + 1);
            !r) {
          return r;
        }
        val.insert_or_assign(std::move(*pk), std::move(mv));
      }
      return {};
    }
  }
  else if constexpr (refl::reflectable<U>) {
    constexpr size_t N = refl::meta<U>::count;
    constexpr bool has_req = [&]<size_t... Is>(std::index_sequence<Is...>) {
      return (false || ... ||
              refl::meta<U>::template field_info<Is>::is_required);
    }(std::make_index_sequence<N>{});
    std::array<bool, (N > 0 ? N : 1)> seen{};
    size_t hint_idx = 0;

    auto dispatch_field = [&](std::string_view name, auto&& fn)
        -> expected<bool, error> {
      if (opts.case_insensitive_keys) {
        return dispatch_by_name_icase(val, name, fn);
      }
      return refl::dispatch_by_name_with_hint(val, name, hint_idx, fn);
    };

    for (const auto& entry : sec.entries) {
      if constexpr (N == 0) {
        if (!opts.allow_unknown_fields) {
          return make_error(errc::unknown_field, entry.key_offset,
                            "unknown field in INI");
        }
      }
      else {
        auto dr = dispatch_field(
            entry.key, [&](auto& field, auto info) -> expected<void, error> {
              if constexpr (has_req) {
                seen[decltype(info)::index] = true;
              }
              return bind_ini_entry(doc_begin, entry, field, opts, depth + 1);
            });
        if (!dr) {
          return unexpected<error>(std::move(dr).error());
        }
        if (!*dr && !opts.allow_unknown_fields) {
          return make_error(errc::unknown_field, entry.key_offset,
                            "unknown field in INI");
        }
      }
    }

    for (const auto& ch : sec.children) {
      if constexpr (N == 0) {
        if (!opts.allow_unknown_fields) {
          return make_error(errc::unknown_field, ch.offset,
                            "unknown section in INI");
        }
      }
      else {
        auto dr = dispatch_field(
            ch.name, [&](auto& field, auto info) -> expected<void, error> {
              if constexpr (has_req) {
                seen[decltype(info)::index] = true;
              }
              return bind_ini_child(doc_begin, ch, field, opts, depth + 1);
            });
        if (!dr) {
          return unexpected<error>(std::move(dr).error());
        }
        if (!*dr && !opts.allow_unknown_fields) {
          return make_error(errc::unknown_field, ch.offset,
                            "unknown section in INI");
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
                  errc::missing_required_field, sec.offset,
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
    return make_error(errc::type_mismatch, sec.offset,
                      "expected INI section target type");
  }
}

template <typename T>
[[nodiscard]] inline expected<void, error> read_ini_root_unwrapped(
    const char* doc_begin, const ini_section& root, T& val,
    const read_options& opts) {
  using U = std::remove_cvref_t<T>;
  if constexpr (optional_type<U>) {
    if (!val.has_value()) {
      val.emplace();
    }
    return read_ini_root_unwrapped(doc_begin, root, *val, opts);
  }
  else if constexpr (unique_ptr_type<U>) {
    if (!val) {
      val = std::make_unique<typename U::element_type>();
    }
    return read_ini_root_unwrapped(doc_begin, root, *val, opts);
  }
  else if constexpr (shared_ptr_type<U>) {
    if (!val) {
      val = std::make_shared<typename U::element_type>();
    }
    return read_ini_root_unwrapped(doc_begin, root, *val, opts);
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
          auto r = read_ini_root_unwrapped(doc_begin, root, cand, opts);
          if (r.has_value()) {
            val.template emplace<I>(std::move(cand));
            matched = true;
            return true;
          }
          if (is_fatal_ini_variant_err(r.error().code)) {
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
      return make_error(errc::type_mismatch, root.offset,
                        "no variant alternative matched INI root");
    }
    return {};
  }
  else if constexpr ((refl::reflectable<U> &&
                      !std::same_as<U, std::monostate>) ||
                     map_container<U>) {
    return bind_ini_section(doc_begin, root, val, opts, 0);
  }
  else {
    return make_error(errc::type_mismatch, root.offset,
                      "INI root target must be a struct or map");
  }
}

template <typename T>
[[nodiscard]] inline expected<void, error> read_ini_root(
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
    codec::text_cursor cur(input.data(), cur_ptr, input.data() + input.size());
    cur.skip_ascii_ws();
    if (auto r = codec::invoke_custom_reader<format>(val, cur, opts); !r) {
      return r;
    }
    cur.skip_ascii_ws();
    if (!cur.eof()) {
      return cur.make_err(errc::trailing_characters,
                          "trailing characters after INI custom value");
    }
    return {};
  }
  else {
    auto doc = parse_ini_document(input, opts);
    if (!doc) {
      return unexpected<error>(std::move(doc).error());
    }
    return read_ini_root_unwrapped(input.data(), *doc, val, opts);
  }
}

}  // namespace iguana::ini::detail
