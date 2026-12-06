#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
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
#include "iguana/ini/options.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"

namespace iguana::ini::detail {

inline constexpr char hex_digits[] = "0123456789abcdef";

[[nodiscard]] constexpr bool is_valid_ini_key(std::string_view sv,
                                              char delimiter) noexcept {
  if (sv.empty()) {
    return false;
  }
  if (sv.front() == ' ' || sv.front() == '\t' || sv.back() == ' ' ||
      sv.back() == '\t' || sv.front() == '[' || sv.front() == ';' ||
      sv.front() == '#') {
    return false;
  }
  for (unsigned char c : sv) {
    if (c < 0x20u || c == 0x7Fu || c == static_cast<unsigned char>(delimiter)) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] constexpr bool is_valid_ini_section_seg(
    std::string_view sv, char section_sep) noexcept {
  if (sv.empty()) {
    return false;
  }
  if (sv.front() == ' ' || sv.front() == '\t' || sv.back() == ' ' ||
      sv.back() == '\t') {
    return false;
  }
  for (unsigned char c : sv) {
    if (c < 0x20u || c == 0x7Fu || c == '[' || c == ']' ||
        c == static_cast<unsigned char>(section_sep)) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] constexpr bool needs_ini_quotes(std::string_view sv,
                                              const write_options& opts,
                                              bool in_array) noexcept {
  if (sv.empty()) {
    return true;
  }
  if (sv.front() == ' ' || sv.front() == '\t' || sv.back() == ' ' ||
      sv.back() == '\t' || sv.front() == '"' || sv.front() == '\'') {
    return true;
  }
  for (unsigned char c : sv) {
    if (c < 0x20u || c == 0x7Fu || c == '"' || c == ';' || c == '#') {
      return true;
    }
    if (in_array && c == static_cast<unsigned char>(opts.array_delimiter)) {
      return true;
    }
  }
  return false;
}

inline void write_ini_string(codec::string_sink& sink, std::string_view sv,
                             const write_options& opts, bool in_array) {
  if (!needs_ini_quotes(sv, opts, in_array)) {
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

template <typename K>
[[nodiscard]] inline expected<void, error> write_ini_key(
    codec::string_sink& sink, const K& key, const write_options& opts) {
  using U = std::remove_cvref_t<K>;
  if constexpr (string_like<U>) {
    const std::string_view sv(key);
    if (!is_valid_ini_key(sv, opts.delimiter)) {
      return make_error(errc::invalid_key, 0, "invalid INI key");
    }
    sink.append(sv);
    return {};
  }
  else if constexpr (bool_type<U>) {
    sink.append(key ? "true" : "false", key ? 4 : 5);
    return {};
  }
  else if constexpr (arithmetic_type<U>) {
    char buf[64];
    auto [ptr, ec] = iguana::detail::to_chars(buf, buf + sizeof(buf), key);
    if (ec != std::errc{}) {
      return make_error(errc::invalid_number, 0,
                        "failed to format INI map key");
    }
    sink.append(buf, static_cast<size_t>(ptr - buf));
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (opts.write_enum_as_string) {
      if (auto name = refl::enum_to_name(key)) {
        if (!is_valid_ini_key(*name, opts.delimiter)) {
          return make_error(errc::invalid_key, 0, "invalid INI enum key");
        }
        sink.append(*name);
        return {};
      }
    }
    return write_ini_key(sink, static_cast<std::underlying_type_t<U>>(key),
                         opts);
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported INI map key type");
    return make_error(errc::unsupported_type, 0, "unsupported INI map key");
  }
}

template <typename K>
[[nodiscard]] inline expected<void, error> push_section_segment(
    std::string& path_buf, const K& key, const write_options& opts) {
  if (!path_buf.empty()) {
    path_buf.push_back(opts.section_separator);
  }
  using U = std::remove_cvref_t<K>;
  if constexpr (string_like<U>) {
    const std::string_view sv(key);
    if (!is_valid_ini_section_seg(sv, opts.section_separator)) {
      return make_error(errc::invalid_table_header, 0,
                        "invalid INI section segment");
    }
    path_buf.append(sv);
    return {};
  }
  else if constexpr (bool_type<U>) {
    path_buf.append(key ? "true" : "false");
    return {};
  }
  else if constexpr (arithmetic_type<U>) {
    char buf[64];
    auto [ptr, ec] = iguana::detail::to_chars(buf, buf + sizeof(buf), key);
    if (ec != std::errc{}) {
      return make_error(errc::invalid_number, 0,
                        "failed to format INI section key");
    }
    const std::string_view sv(buf, static_cast<size_t>(ptr - buf));
    if (!is_valid_ini_section_seg(sv, opts.section_separator)) {
      return make_error(errc::invalid_table_header, 0,
                        "invalid INI section segment");
    }
    path_buf.append(sv);
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (opts.write_enum_as_string) {
      if (auto name = refl::enum_to_name(key)) {
        if (!is_valid_ini_section_seg(*name, opts.section_separator)) {
          return make_error(errc::invalid_table_header, 0,
                            "invalid INI enum section segment");
        }
        path_buf.append(*name);
        return {};
      }
    }
    return push_section_segment(
        path_buf, static_cast<std::underlying_type_t<U>>(key), opts);
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported INI section key type");
    return make_error(errc::unsupported_type, 0,
                      "unsupported INI section key");
  }
}

enum class entry_kind : uint8_t {
  omit,
  empty_val,
  entry_val,
  subtable,
  struct_seq,
};

template <typename T>
struct unwrap_write_elem {
  using type = std::remove_cvref_t<T>;
};

template <typename T>
  requires smart_ptr_type<T>
struct unwrap_write_elem<T> {
  using type = typename unwrap_write_elem<
      typename std::remove_cvref_t<T>::element_type>::type;
};

template <typename T>
struct unwrap_write_elem<std::optional<T>> {
  using type = typename unwrap_write_elem<T>::type;
};

template <typename E>
consteval bool is_write_table_like() noexcept {
  using U = typename unwrap_write_elem<E>::type;
  return !codec::has_custom_writer<U, format, codec::string_sink,
                                   write_options> &&
         !std::same_as<U, std::monostate> &&
         (refl::reflectable<U> || map_container<U>);
}

template <typename T>
[[nodiscard]] expected<entry_kind, error> classify_entry(
    const T& val, const write_options& opts) noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (codec::has_custom_writer<U, format, codec::string_sink,
                                         write_options>) {
    return entry_kind::entry_val;
  }
  else if constexpr (optional_type<U> || smart_ptr_type<U>) {
    if (!val) {
      return opts.omit_empty_optional ? entry_kind::omit
                                      : entry_kind::empty_val;
    }
    return classify_entry(*val, opts);
  }
  else if constexpr (variant_type<U>) {
    if (val.valueless_by_exception()) [[unlikely]] {
      return make_error(errc::invalid_argument, 0,
                        "cannot serialize valueless std::variant");
    }
    return std::visit(
        [&](const auto& alt) -> expected<entry_kind, error> {
          if constexpr (std::same_as<std::remove_cvref_t<decltype(alt)>,
                                     std::monostate>) {
            return opts.omit_empty_optional ? entry_kind::omit
                                            : entry_kind::empty_val;
          }
          else {
            return classify_entry(alt, opts);
          }
        },
        val);
  }
  else if constexpr ((refl::reflectable<U> &&
                      !std::same_as<U, std::monostate>) ||
                     map_container<U>) {
    return entry_kind::subtable;
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U>) {
    if constexpr (std::same_as<U, std::vector<bool>>) {
      return entry_kind::entry_val;
    }
    else {
      using elem_t = std::remove_cvref_t<decltype(*std::begin(val))>;
      if constexpr (is_write_table_like<elem_t>()) {
        return entry_kind::struct_seq;
      }
      else {
        return entry_kind::entry_val;
      }
    }
  }
  else {
    return entry_kind::entry_val;
  }
}

struct write_state {
  std::string path_buf{};
  bool has_output{false};
};

inline void write_delimiter(codec::string_sink& sink, const write_options& opts,
                            bool has_rhs) {
  if (opts.spaces_around_delimiter) {
    sink.push_back(' ');
    sink.push_back(opts.delimiter);
    if (has_rhs) {
      sink.push_back(' ');
    }
  }
  else {
    sink.push_back(opts.delimiter);
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_ini_scalar(codec::string_sink& sink,
                                                     const T& val,
                                                     const write_options& opts,
                                                     bool in_array) {
  using U = std::remove_cvref_t<T>;
  if constexpr (codec::has_custom_writer<U, format, codec::string_sink,
                                         write_options>) {
    return codec::invoke_custom_writer<format>(val, sink, opts);
  }
  else if constexpr (std::same_as<U, std::nullptr_t>) {
    return make_error(errc::unsupported_type, 0,
                      "INI does not support std::nullptr_t");
  }
  else if constexpr (bool_type<U>) {
    sink.append(val ? "true" : "false", val ? 4 : 5);
    return {};
  }
  else if constexpr (std::same_as<U, char>) {
    write_ini_string(sink, std::string_view(&val, 1), opts, in_array);
    return {};
  }
  else if constexpr (integral_type<U>) {
    char* p = sink.ensure(32);
    char* end = iguana::detail::fast_itoa(p, val);
    sink.advance(static_cast<size_t>(end - p));
    return {};
  }
  else if constexpr (floating_type<U>) {
    if (std::isnan(val)) {
      sink.append("nan", 3);
      return {};
    }
    if (std::isinf(val)) {
      sink.append(val < 0 ? "-inf" : "inf", val < 0 ? 4 : 3);
      return {};
    }
    char buf[64];
    auto [ptr, ec] = iguana::detail::to_chars(buf, buf + sizeof(buf), val);
    if (ec != std::errc{}) {
      return make_error(errc::invalid_number, 0,
                        "failed to format floating-point value");
    }
    sink.append(buf, static_cast<size_t>(ptr - buf));
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (opts.write_enum_as_string) {
      if (auto name = refl::enum_to_name(val)) {
        write_ini_string(sink, *name, opts, in_array);
        return {};
      }
    }
    return write_ini_scalar(sink, static_cast<std::underlying_type_t<U>>(val),
                            opts, in_array);
  }
  else if constexpr (string_like<U>) {
    write_ini_string(sink, std::string_view{val}, opts, in_array);
    return {};
  }
  else if constexpr (optional_type<U> || smart_ptr_type<U>) {
    if (!val) {
      return make_error(errc::unsupported_type, 0,
                        "INI arrays cannot contain empty optional or null");
    }
    return write_ini_scalar(sink, *val, opts, in_array);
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
            return make_error(errc::unsupported_type, 0,
                              "INI arrays cannot contain std::monostate");
          }
          else {
            return write_ini_scalar(sink, alt, opts, in_array);
          }
        },
        val);
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U> || pair_type<U> || tuple_type<U> ||
                     map_container<U> || refl::reflectable<U>) {
    return make_error(errc::unsupported_type, 0,
                      "INI does not support nested arrays or structs inside scalar list");
  }
  else {
    static_assert(sizeof(U) == 0, "type is not serializable to INI");
    return make_error(errc::unsupported_type, 0,
                      "type is not serializable to INI");
  }
}

template <typename K, typename T>
[[nodiscard]] expected<void, error> write_ini_entry_value(
    codec::string_sink& sink, const K& key, const T& val,
    const write_options& opts, write_state& st) {
  using U = std::remove_cvref_t<T>;
  if constexpr (codec::has_custom_writer<U, format, codec::string_sink,
                                         write_options>) {
    if (auto kr = write_ini_key(sink, key, opts); !kr) {
      return kr;
    }
    write_delimiter(sink, opts, true);
    if (auto r = codec::invoke_custom_writer<format>(val, sink, opts); !r) {
      return r;
    }
    sink.push_back('\n');
    st.has_output = true;
    return {};
  }
  else if constexpr (optional_type<U> || smart_ptr_type<U>) {
    return write_ini_entry_value(sink, key, *val, opts, st);
  }
  else if constexpr (variant_type<U>) {
    return std::visit(
        [&](const auto& alt) -> expected<void, error> {
          if constexpr (std::same_as<std::remove_cvref_t<decltype(alt)>,
                                     std::monostate>) {
            return make_error(errc::unsupported_type, 0,
                              "INI does not support std::monostate values");
          }
          else {
            return write_ini_entry_value(sink, key, alt, opts, st);
          }
        },
        val);
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U>) {
    if (opts.write_array_as_repeated_keys) {
      for (auto&& elem : val) {
        if (auto kr = write_ini_key(sink, key, opts); !kr) {
          return kr;
        }
        write_delimiter(sink, opts, true);
        if constexpr (std::same_as<U, std::vector<bool>>) {
          const bool b = elem;
          if (auto r = write_ini_scalar(sink, b, opts, true); !r) {
            return r;
          }
        }
        else {
          if (auto r = write_ini_scalar(sink, elem, opts, true); !r) {
            return r;
          }
        }
        sink.push_back('\n');
        st.has_output = true;
      }
      return {};
    }
    if (auto kr = write_ini_key(sink, key, opts); !kr) {
      return kr;
    }
    const bool non_empty = std::begin(val) != std::end(val);
    write_delimiter(sink, opts, non_empty);
    bool first = true;
    for (auto&& elem : val) {
      if (!first) {
        sink.push_back(opts.array_delimiter);
        sink.push_back(' ');
      }
      first = false;
      if constexpr (std::same_as<U, std::vector<bool>>) {
        const bool b = elem;
        if (auto r = write_ini_scalar(sink, b, opts, true); !r) {
          return r;
        }
      }
      else {
        if (auto r = write_ini_scalar(sink, elem, opts, true); !r) {
          return r;
        }
      }
    }
    sink.push_back('\n');
    st.has_output = true;
    return {};
  }
  else if constexpr (pair_type<U>) {
    if (opts.write_array_as_repeated_keys) {
      for (int idx = 0; idx < 2; ++idx) {
        if (auto kr = write_ini_key(sink, key, opts); !kr) {
          return kr;
        }
        write_delimiter(sink, opts, true);
        auto r = (idx == 0) ? write_ini_scalar(sink, val.first, opts, true)
                            : write_ini_scalar(sink, val.second, opts, true);
        if (!r) {
          return r;
        }
        sink.push_back('\n');
        st.has_output = true;
      }
      return {};
    }
    if (auto kr = write_ini_key(sink, key, opts); !kr) {
      return kr;
    }
    write_delimiter(sink, opts, true);
    if (auto r = write_ini_scalar(sink, val.first, opts, true); !r) {
      return r;
    }
    sink.push_back(opts.array_delimiter);
    sink.push_back(' ');
    if (auto r = write_ini_scalar(sink, val.second, opts, true); !r) {
      return r;
    }
    sink.push_back('\n');
    st.has_output = true;
    return {};
  }
  else if constexpr (tuple_type<U>) {
    constexpr size_t N = std::tuple_size_v<U>;
    if (opts.write_array_as_repeated_keys) {
      expected<void, error> status{};
      [&]<size_t... Is>(std::index_sequence<Is...>) {
        auto step = [&](auto idx_c) -> bool {
          constexpr size_t I = decltype(idx_c)::value;
          if (auto kr = write_ini_key(sink, key, opts); !kr) {
            status = std::move(kr);
            return false;
          }
          write_delimiter(sink, opts, true);
          if (auto r = write_ini_scalar(sink, std::get<I>(val), opts, true);
              !r) {
            status = std::move(r);
            return false;
          }
          sink.push_back('\n');
          st.has_output = true;
          return true;
        };
        (step(std::integral_constant<size_t, Is>{}) && ...);
      }(std::make_index_sequence<N>{});
      return status;
    }
    if (auto kr = write_ini_key(sink, key, opts); !kr) {
      return kr;
    }
    write_delimiter(sink, opts, N > 0);
    if constexpr (N > 0) {
      expected<void, error> status{};
      [&]<size_t... Is>(std::index_sequence<Is...>) {
        auto step = [&](auto idx_c) -> bool {
          constexpr size_t I = decltype(idx_c)::value;
          if constexpr (I > 0) {
            sink.push_back(opts.array_delimiter);
            sink.push_back(' ');
          }
          auto r = write_ini_scalar(sink, std::get<I>(val), opts, true);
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
    }
    sink.push_back('\n');
    st.has_output = true;
    return {};
  }
  else {
    if (auto kr = write_ini_key(sink, key, opts); !kr) {
      return kr;
    }
    write_delimiter(sink, opts, true);
    if (auto r = write_ini_scalar(sink, val, opts, false); !r) {
      return r;
    }
    sink.push_back('\n');
    st.has_output = true;
    return {};
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_ini_section_body(
    codec::string_sink& sink, const T& val, const write_options& opts,
    write_state& st);

template <typename T>
[[nodiscard]] expected<void, error> write_ini_subtable(
    codec::string_sink& sink, const T& val, const write_options& opts,
    write_state& st) {
  using U = std::remove_cvref_t<T>;
  if constexpr (optional_type<U> || smart_ptr_type<U>) {
    return write_ini_subtable(sink, *val, opts, st);
  }
  else if constexpr (variant_type<U>) {
    return std::visit(
        [&](const auto& alt) -> expected<void, error> {
          using A = std::remove_cvref_t<decltype(alt)>;
          if constexpr (std::same_as<A, std::monostate>) {
            return make_error(errc::unsupported_type, 0,
                              "cannot write std::monostate as INI section");
          }
          else {
            return write_ini_subtable(sink, alt, opts, st);
          }
        },
        val);
  }
  else if constexpr (refl::reflectable<U> || map_container<U>) {
    if (opts.blank_line_between_sections && st.has_output) {
      sink.push_back('\n');
    }
    sink.push_back('[');
    sink.append(st.path_buf);
    sink.append("]\n", 2);
    st.has_output = true;
    return write_ini_section_body(sink, val, opts, st);
  }
  else {
    return make_error(errc::unsupported_type, 0, "expected INI section type");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_ini_struct_seq(
    codec::string_sink& sink, const T& val, const write_options& opts,
    write_state& st) {
  using U = std::remove_cvref_t<T>;
  if constexpr (optional_type<U> || smart_ptr_type<U>) {
    return write_ini_struct_seq(sink, *val, opts, st);
  }
  else if constexpr (variant_type<U>) {
    return std::visit(
        [&](const auto& alt) -> expected<void, error> {
          using A = std::remove_cvref_t<decltype(alt)>;
          if constexpr (std::same_as<A, std::monostate>) {
            return make_error(errc::unsupported_type, 0,
                              "expected INI struct sequence");
          }
          else {
            return write_ini_struct_seq(sink, alt, opts, st);
          }
        },
        val);
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U>) {
    size_t idx = 0;
    for (const auto& elem : val) {
      using E = std::remove_cvref_t<decltype(elem)>;
      if constexpr (optional_type<E> || smart_ptr_type<E>) {
        if (!elem) {
          return make_error(errc::unsupported_type, 0,
                            "INI arrays cannot contain empty optional or null");
        }
      }
      const size_t saved_len = st.path_buf.size();
      if (auto pr = push_section_segment(st.path_buf, idx, opts); !pr) {
        st.path_buf.resize(saved_len);
        return pr;
      }
      if (opts.blank_line_between_sections && st.has_output) {
        sink.push_back('\n');
      }
      sink.push_back('[');
      sink.append(st.path_buf);
      sink.append("]\n", 2);
      st.has_output = true;
      expected<void, error> r{};
      if constexpr (optional_type<E> || smart_ptr_type<E>) {
        r = write_ini_section_body(sink, *elem, opts, st);
      }
      else {
        r = write_ini_section_body(sink, elem, opts, st);
      }
      st.path_buf.resize(saved_len);
      if (!r) {
        return r;
      }
      ++idx;
    }
    return {};
  }
  else {
    return make_error(errc::unsupported_type, 0, "expected INI struct sequence");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_ini_section_body(
    codec::string_sink& sink, const T& val, const write_options& opts,
    write_state& st) {
  using U = std::remove_cvref_t<T>;
  if constexpr (refl::reflectable<U>) {
    constexpr size_t N = refl::meta<U>::count;
    if constexpr (N == 0) {
      return {};
    }
    else {
      // Pass 1: entries inside current section
      auto r1 = refl::for_each_field(
          val, [&](const auto& field, auto info) -> expected<void, error> {
            auto kind_res = classify_entry(field, opts);
            if (!kind_res) {
              return unexpected<error>(std::move(kind_res).error());
            }
            if (*kind_res == entry_kind::empty_val) {
              if (auto kr = write_ini_key(sink, info.name, opts); !kr) {
                return kr;
              }
              write_delimiter(sink, opts, false);
              sink.push_back('\n');
              st.has_output = true;
              return {};
            }
            if (*kind_res != entry_kind::entry_val) {
              return {};
            }
            return write_ini_entry_value(sink, info.name, field, opts, st);
          });
      if (!r1) {
        return r1;
      }

      // Pass 2: [section] and [section.0] subsections
      return refl::for_each_field(
          val, [&](const auto& field, auto info) -> expected<void, error> {
            auto kind_res = classify_entry(field, opts);
            if (!kind_res) {
              return unexpected<error>(std::move(kind_res).error());
            }
            if (*kind_res != entry_kind::subtable &&
                *kind_res != entry_kind::struct_seq) {
              return {};
            }
            const size_t saved_len = st.path_buf.size();
            if (auto pr = push_section_segment(st.path_buf, info.name, opts);
                !pr) {
              st.path_buf.resize(saved_len);
              return pr;
            }
            expected<void, error> r{};
            if (*kind_res == entry_kind::subtable) {
              r = write_ini_subtable(sink, field, opts, st);
            }
            else {
              r = write_ini_struct_seq(sink, field, opts, st);
            }
            st.path_buf.resize(saved_len);
            return r;
          });
    }
  }
  else if constexpr (map_container<U>) {
    for (const auto& [k, v] : val) {
      auto kind_res = classify_entry(v, opts);
      if (!kind_res) {
        return unexpected<error>(std::move(kind_res).error());
      }
      if (*kind_res == entry_kind::empty_val) {
        if (auto kr = write_ini_key(sink, k, opts); !kr) {
          return kr;
        }
        write_delimiter(sink, opts, false);
        sink.push_back('\n');
        st.has_output = true;
      }
      else if (*kind_res == entry_kind::entry_val) {
        if (auto r = write_ini_entry_value(sink, k, v, opts, st); !r) {
          return r;
        }
      }
    }
    for (const auto& [k, v] : val) {
      auto kind_res = classify_entry(v, opts);
      if (!kind_res) {
        return unexpected<error>(std::move(kind_res).error());
      }
      if (*kind_res != entry_kind::subtable &&
          *kind_res != entry_kind::struct_seq) {
        continue;
      }
      const size_t saved_len = st.path_buf.size();
      if (auto pr = push_section_segment(st.path_buf, k, opts); !pr) {
        st.path_buf.resize(saved_len);
        return pr;
      }
      expected<void, error> r{};
      if (*kind_res == entry_kind::subtable) {
        r = write_ini_subtable(sink, v, opts, st);
      }
      else {
        r = write_ini_struct_seq(sink, v, opts, st);
      }
      st.path_buf.resize(saved_len);
      if (!r) {
        return r;
      }
    }
    return {};
  }
  else {
    return make_error(errc::type_mismatch, 0, "expected INI section type");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_ini_root_unwrapped(
    codec::string_sink& sink, const T& val, const write_options& opts) {
  using U = std::remove_cvref_t<T>;
  if constexpr (codec::has_custom_writer<U, format, codec::string_sink,
                                         write_options>) {
    return codec::invoke_custom_writer<format>(val, sink, opts);
  }
  else if constexpr (optional_type<U> || smart_ptr_type<U>) {
    if (!val) {
      return make_error(errc::type_mismatch, 0,
                        "INI root value cannot be empty");
    }
    return write_ini_root_unwrapped(sink, *val, opts);
  }
  else if constexpr (variant_type<U>) {
    if (val.valueless_by_exception()) [[unlikely]] {
      return make_error(errc::invalid_argument, 0,
                        "cannot serialize valueless std::variant");
    }
    return std::visit(
        [&](const auto& alt) -> expected<void, error> {
          return write_ini_root_unwrapped(sink, alt, opts);
        },
        val);
  }
  else if constexpr ((refl::reflectable<U> &&
                      !std::same_as<U, std::monostate>) ||
                     map_container<U>) {
    write_state st{};
    return write_ini_section_body(sink, val, opts, st);
  }
  else {
    return make_error(errc::type_mismatch, 0,
                      "INI root value must be a struct or map");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_ini_root(codec::string_sink& sink,
                                                   const T& val,
                                                   const write_options& opts) {
  using U = std::remove_cvref_t<T>;
  static_assert(
      codec::has_custom_writer<U, format, codec::string_sink, write_options> ||
          refl::reflectable<U> || map_container<U> || optional_type<U> ||
          smart_ptr_type<U> || variant_type<U>,
      "INI root value must be a struct, map, or custom_codec type");
  return write_ini_root_unwrapped(sink, val, opts);
}

}  // namespace iguana::ini::detail
