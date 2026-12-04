#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "iguana/codec/codec.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/charconv.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"
#include "iguana/yaml/options.hpp"

namespace iguana::yaml::detail {

inline constexpr char hex_digits[] = "0123456789abcdef";

[[nodiscard]] constexpr bool eq_ascii_icase(std::string_view a,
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

[[nodiscard]] inline bool looks_like_yaml_number(std::string_view sv) noexcept {
  if (sv.empty()) {
    return false;
  }
  size_t i = 0;
  if (sv[i] == '+' || sv[i] == '-') {
    ++i;
    if (i >= sv.size()) {
      return false;
    }
  }
  bool has_digit = false;
  while (i < sv.size() && sv[i] >= '0' && sv[i] <= '9') {
    has_digit = true;
    ++i;
  }
  if (i < sv.size() && sv[i] == '.') {
    ++i;
    while (i < sv.size() && sv[i] >= '0' && sv[i] <= '9') {
      has_digit = true;
      ++i;
    }
  }
  if (!has_digit) {
    return false;
  }
  if (i < sv.size() && (sv[i] == 'e' || sv[i] == 'E')) {
    ++i;
    if (i < sv.size() && (sv[i] == '+' || sv[i] == '-')) {
      ++i;
    }
    if (i >= sv.size() || sv[i] < '0' || sv[i] > '9') {
      return false;
    }
    while (i < sv.size() && sv[i] >= '0' && sv[i] <= '9') {
      ++i;
    }
  }
  return i == sv.size();
}

[[nodiscard]] inline bool needs_yaml_quotes(std::string_view sv) noexcept {
  if (sv.empty()) {
    return true;
  }
  if (sv.front() == ' ' || sv.front() == '\t' || sv.back() == ' ' ||
      sv.back() == '\t') {
    return true;
  }
  const char c0 = sv.front();
  if (c0 == '-' || c0 == '?' || c0 == ':' || c0 == ',' || c0 == '[' ||
      c0 == ']' || c0 == '{' || c0 == '}' || c0 == '#' || c0 == '&' ||
      c0 == '*' || c0 == '!' || c0 == '|' || c0 == '>' || c0 == '\'' ||
      c0 == '"' || c0 == '%' || c0 == '@' || c0 == '`') {
    return true;
  }
  if (sv.back() == ':') {
    return true;
  }
  for (size_t i = 0; i < sv.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(sv[i]);
    if (c < 0x20u || c == 0x7Fu || c == '"' || c == '\\') {
      return true;
    }
    if (c == ':' && i + 1 < sv.size() &&
        (sv[i + 1] == ' ' || sv[i + 1] == '\t')) {
      return true;
    }
    if (c == '#' && i > 0 && (sv[i - 1] == ' ' || sv[i - 1] == '\t')) {
      return true;
    }
  }
  if (sv == "~" || eq_ascii_icase(sv, "null") || eq_ascii_icase(sv, "true") ||
      eq_ascii_icase(sv, "false") || eq_ascii_icase(sv, "yes") ||
      eq_ascii_icase(sv, "no") || eq_ascii_icase(sv, "on") ||
      eq_ascii_icase(sv, "off") || eq_ascii_icase(sv, ".inf") ||
      eq_ascii_icase(sv, "+.inf") || eq_ascii_icase(sv, "-.inf") ||
      eq_ascii_icase(sv, ".nan") || looks_like_yaml_number(sv)) {
    return true;
  }
  return false;
}

inline void write_yaml_string(codec::string_sink& sink, std::string_view sv) {
  if (!needs_yaml_quotes(sv)) {
    sink.append(sv);
    return;
  }
  sink.push_back('"');
  for (unsigned char c : sv) {
    switch (c) {
      case '"':
        sink.append("\\\"", 2);
        break;
      case '\\':
        sink.append("\\\\", 2);
        break;
      case '\b':
        sink.append("\\b", 2);
        break;
      case '\f':
        sink.append("\\f", 2);
        break;
      case '\n':
        sink.append("\\n", 2);
        break;
      case '\r':
        sink.append("\\r", 2);
        break;
      case '\t':
        sink.append("\\t", 2);
        break;
      default:
        if (c < 0x20u || c == 0x7Fu) {
          char esc[6] = {'\\', 'u', '0', '0', hex_digits[(c >> 4) & 0xFu],
                         hex_digits[c & 0xFu]};
          sink.append(esc, 6);
        }
        else {
          sink.push_back(static_cast<char>(c));
        }
        break;
    }
  }
  sink.push_back('"');
}

template <typename T>
[[nodiscard]] bool is_yaml_block_non_empty(const T& val) noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (optional_type<U> || smart_ptr_type<U>) {
    return val ? is_yaml_block_non_empty(*val) : false;
  }
  else if constexpr (variant_type<U>) {
    if (val.valueless_by_exception()) [[unlikely]] {
      return false;
    }
    return std::visit(
        [](const auto& alt) -> bool {
          return is_yaml_block_non_empty(alt);
        },
        val);
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U>) {
    return std::begin(val) != std::end(val);
  }
  else if constexpr (map_container<U>) {
    return !val.empty();
  }
  else if constexpr (pair_type<U>) {
    return true;
  }
  else if constexpr (tuple_type<U>) {
    return std::tuple_size_v<U> > 0;
  }
  else if constexpr (refl::reflectable<U>) {
    return refl::meta<U>::count > 0;
  }
  else {
    return false;
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_yaml_inline_or_block(
    codec::string_sink& sink, const T& val, const write_options& opts,
    size_t child_indent, bool already_indented, bool first_inline);

template <typename T>
[[nodiscard]] expected<void, error> write_yaml_block_seq_item_unwrapped(
    codec::string_sink& sink, const T& elem, const write_options& opts,
    size_t seq_indent);

template <typename T>
[[nodiscard]] expected<void, error> write_yaml_block_seq_item(
    codec::string_sink& sink, const T& elem, const write_options& opts,
    size_t seq_indent) {
  using U = std::remove_cvref_t<T>;
  sink.append_chars(seq_indent, ' ');
  if constexpr (optional_type<U> || smart_ptr_type<U>) {
    if (!elem) {
      sink.append("- null\n", 7);
      return {};
    }
    return write_yaml_block_seq_item_unwrapped(sink, *elem, opts, seq_indent);
  }
  else {
    return write_yaml_block_seq_item_unwrapped(sink, elem, opts, seq_indent);
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_yaml_block_seq_item_unwrapped(
    codec::string_sink& sink, const T& elem, const write_options& opts,
    size_t seq_indent) {
  using U = std::remove_cvref_t<T>;
  if constexpr (variant_type<U>) {
    if (elem.valueless_by_exception()) [[unlikely]] {
      return make_error(errc::invalid_argument, 0,
                        "cannot serialize valueless std::variant");
    }
    return std::visit(
        [&](const auto& alt) -> expected<void, error> {
          if constexpr (std::same_as<std::remove_cvref_t<decltype(alt)>,
                                     std::monostate>) {
            sink.append("- null\n", 7);
            return {};
          }
          else {
            return write_yaml_block_seq_item_unwrapped(sink, alt, opts,
                                                       seq_indent);
          }
        },
        elem);
  }
  else if constexpr ((refl::reflectable<U> || map_container<U>) &&
                     !codec::has_custom_writer<U, format, codec::string_sink,
                                               write_options>) {
    if (!is_yaml_block_non_empty(elem)) {
      sink.append("- {}\n", 5);
      return {};
    }
    sink.append("- ", 2);
    return write_yaml_inline_or_block(sink, elem, opts, seq_indent + 2, false,
                                      true);
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U> || pair_type<U> || tuple_type<U>) {
    if (!is_yaml_block_non_empty(elem)) {
      sink.append("- []\n", 5);
      return {};
    }
    sink.append("-\n", 2);
    return write_yaml_inline_or_block(sink, elem, opts, seq_indent + opts.indent,
                                      true, false);
  }
  else {
    sink.append("- ", 2);
    return write_yaml_inline_or_block(sink, elem, opts, seq_indent + 2, false,
                                      false);
  }
}

template <typename K>
[[nodiscard]] inline expected<void, error> write_yaml_key(
    codec::string_sink& sink, const K& key, const write_options& opts) {
  using U = std::remove_cvref_t<K>;
  if constexpr (string_like<U>) {
    write_yaml_string(sink, std::string_view{key});
    return {};
  }
  else if constexpr (arithmetic_type<U>) {
    char buf[64];
    auto [ptr, ec] = iguana::detail::to_chars(buf, buf + sizeof(buf), key);
    if (ec != std::errc{}) {
      return make_error(errc::invalid_number, 0,
                        "failed to format YAML map key");
    }
    sink.append(buf, static_cast<size_t>(ptr - buf));
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (opts.write_enum_as_string) {
      if (auto name = refl::enum_to_name(key)) {
        write_yaml_string(sink, *name);
        return {};
      }
    }
    return write_yaml_key(sink, static_cast<std::underlying_type_t<U>>(key),
                          opts);
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported YAML map key type");
    return make_error(errc::unsupported_type, 0, "unsupported YAML key");
  }
}

template <typename V>
[[nodiscard]] expected<void, error> write_yaml_kv_value(
    codec::string_sink& sink, const V& v, const write_options& opts,
    size_t current_indent) {
  if (is_yaml_block_non_empty(v)) {
    sink.push_back('\n');
    return write_yaml_inline_or_block(sink, v, opts,
                                      current_indent + opts.indent, true,
                                      false);
  }
  sink.push_back(' ');
  return write_yaml_inline_or_block(sink, v, opts, current_indent + opts.indent,
                                    false, false);
}

template <typename T>
[[nodiscard]] expected<void, error> write_yaml_inline_or_block(
    codec::string_sink& sink, const T& val, const write_options& opts,
    size_t indent, bool at_new_line, bool first_inline) {
  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_writer<U, format, codec::string_sink,
                                         write_options>) {
    auto r = codec::invoke_custom_writer<format>(val, sink, opts);
    if (!r) return r;
    sink.push_back('\n');
    return {};
  }
  else if constexpr (std::same_as<U, std::nullptr_t>) {
    sink.append("null\n", 5);
    return {};
  }
  else if constexpr (bool_type<U>) {
    sink.append(val ? "true\n" : "false\n", val ? 5 : 6);
    return {};
  }
  else if constexpr (std::same_as<U, char>) {
    write_yaml_string(sink, std::string_view(&val, 1));
    sink.push_back('\n');
    return {};
  }
  else if constexpr (integral_type<U>) {
    char buf[64];
    auto [ptr, ec] = iguana::detail::to_chars(buf, buf + sizeof(buf), val);
    if (ec != std::errc{}) {
      return make_error(errc::invalid_number, 0, "failed to format integer");
    }
    sink.append(buf, static_cast<size_t>(ptr - buf));
    sink.push_back('\n');
    return {};
  }
  else if constexpr (floating_type<U>) {
    if (std::isnan(val)) {
      sink.append(".nan\n", 5);
      return {};
    }
    if (std::isinf(val)) {
      sink.append(val < 0 ? "-.inf\n" : ".inf\n", val < 0 ? 6 : 5);
      return {};
    }
    char buf[64];
    auto [ptr, ec] = iguana::detail::to_chars(buf, buf + sizeof(buf), val);
    if (ec != std::errc{}) {
      return make_error(errc::invalid_number, 0, "failed to format float");
    }
    sink.append(buf, static_cast<size_t>(ptr - buf));
    sink.push_back('\n');
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (opts.write_enum_as_string) {
      if (auto name = refl::enum_to_name(val)) {
        write_yaml_string(sink, *name);
        sink.push_back('\n');
        return {};
      }
    }
    return write_yaml_inline_or_block(
        sink, static_cast<std::underlying_type_t<U>>(val), opts, indent,
        at_new_line, first_inline);
  }
  else if constexpr (string_like<U>) {
    write_yaml_string(sink, std::string_view{val});
    sink.push_back('\n');
    return {};
  }
  else if constexpr (optional_type<U> || smart_ptr_type<U>) {
    if (!val) {
      sink.append("null\n", 5);
      return {};
    }
    return write_yaml_inline_or_block(sink, *val, opts, indent, at_new_line,
                                      first_inline);
  }
  else if constexpr (variant_type<U>) {
    if (val.valueless_by_exception()) [[unlikely]] {
      return make_error(errc::invalid_argument, 0,
                        "cannot serialize valueless std::variant");
    }
    return std::visit(
        [&](const auto& alt) -> expected<void, error> {
          if constexpr (std::same_as<std::remove_cvref_t<decltype(alt)>,
                                     std::monostate>) {
            sink.append("null\n", 5);
            return {};
          }
          else {
            return write_yaml_inline_or_block(sink, alt, opts, indent,
                                              at_new_line, first_inline);
          }
        },
        val);
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U>) {
    if (std::begin(val) == std::end(val)) {
      sink.append("[]\n", 3);
      return {};
    }
    for (auto&& elem : val) {
      if constexpr (std::same_as<U, std::vector<bool>>) {
        const bool b = elem;
        if (auto r = write_yaml_block_seq_item(sink, b, opts, indent); !r) {
          return r;
        }
      }
      else {
        if (auto r = write_yaml_block_seq_item(sink, elem, opts, indent); !r) {
          return r;
        }
      }
    }
    return {};
  }
  else if constexpr (pair_type<U>) {
    if (auto r1 = write_yaml_block_seq_item(sink, val.first, opts, indent);
        !r1) {
      return r1;
    }
    return write_yaml_block_seq_item(sink, val.second, opts, indent);
  }
  else if constexpr (tuple_type<U>) {
    constexpr size_t N = std::tuple_size_v<U>;
    if constexpr (N == 0) {
      sink.append("[]\n", 3);
      return {};
    }
    else {
      expected<void, error> status{};
      [&]<size_t... Is>(std::index_sequence<Is...>) {
        auto step = [&](auto idx_c) -> bool {
          constexpr size_t I = decltype(idx_c)::value;
          auto r = write_yaml_block_seq_item(sink, std::get<I>(val), opts,
                                             indent);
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
  }
  else if constexpr (map_container<U>) {
    if (val.empty()) {
      sink.append("{}\n", 3);
      return {};
    }
    bool first = true;
    for (const auto& [k, v] : val) {
      if (!(first && first_inline)) {
        sink.append_chars(indent, ' ');
      }
      first = false;
      if (auto kr = write_yaml_key(sink, k, opts); !kr) {
        return kr;
      }
      sink.push_back(':');
      if (auto vr = write_yaml_kv_value(sink, v, opts, indent); !vr) {
        return vr;
      }
    }
    return {};
  }
  else if constexpr (refl::reflectable<U>) {
    constexpr size_t N = refl::meta<U>::count;
    if constexpr (N == 0) {
      sink.append("{}\n", 3);
      return {};
    }
    else {
      return refl::for_each_field(
          val, [&](const auto& field, auto info) -> expected<void, error> {
            constexpr size_t I = decltype(info)::index;
            if constexpr (I == 0) {
              if (!first_inline) {
                sink.append_chars(indent, ' ');
              }
            }
            else {
              sink.append_chars(indent, ' ');
            }
            write_yaml_string(sink, info.name);
            sink.push_back(':');
            return write_yaml_kv_value(sink, field, opts, indent);
          });
    }
  }
  else {
    static_assert(sizeof(U) == 0, "type is not serializable to YAML");
    return make_error(errc::unsupported_type, 0,
                      "type is not serializable to YAML");
  }
}

}  // namespace iguana::yaml::detail
