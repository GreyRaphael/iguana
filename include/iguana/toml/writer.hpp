#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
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
#include "iguana/toml/datetime.hpp"
#include "iguana/toml/options.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"

namespace iguana::toml::detail {

inline constexpr char hex_digits[] = "0123456789abcdef";

[[nodiscard]] constexpr bool is_toml_bare_key(std::string_view sv) noexcept {
  if (sv.empty()) {
    return false;
  }
  for (unsigned char c : sv) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!ok) {
      return false;
    }
  }
  return true;
}

inline void write_toml_basic_string(codec::string_sink& sink,
                                    std::string_view sv, bool escape_unicode) {
  sink.push_back('"');
  const char* p = sv.data();
  const char* end = p + sv.size();
  const char* run_start = p;
  while (p < end) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c >= 0x20u && c != '"' && c != '\\' && c != 0x7Fu &&
        (!escape_unicode || c < 0x80u)) {
      ++p;
      continue;
    }
    if (p > run_start) {
      sink.append(run_start, static_cast<size_t>(p - run_start));
    }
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
          uint32_t cp = c;
          size_t adv = 1;
          if ((c & 0xE0u) == 0xC0u && p + 1 < end &&
              (static_cast<unsigned char>(p[1]) & 0xC0u) == 0x80u) {
            cp = ((c & 0x1Fu) << 6) |
                 (static_cast<unsigned char>(p[1]) & 0x3Fu);
            adv = 2;
          }
          else if ((c & 0xF0u) == 0xE0u && p + 2 < end &&
                   (static_cast<unsigned char>(p[1]) & 0xC0u) == 0x80u &&
                   (static_cast<unsigned char>(p[2]) & 0xC0u) == 0x80u) {
            cp = ((c & 0x0Fu) << 12) |
                 ((static_cast<unsigned char>(p[1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(p[2]) & 0x3Fu);
            adv = 3;
          }
          else if ((c & 0xF8u) == 0xF0u && p + 3 < end &&
                   (static_cast<unsigned char>(p[1]) & 0xC0u) == 0x80u &&
                   (static_cast<unsigned char>(p[2]) & 0xC0u) == 0x80u &&
                   (static_cast<unsigned char>(p[3]) & 0xC0u) == 0x80u) {
            cp = ((c & 0x07u) << 18) |
                 ((static_cast<unsigned char>(p[1]) & 0x3Fu) << 12) |
                 ((static_cast<unsigned char>(p[2]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(p[3]) & 0x3Fu);
            adv = 4;
          }
          if (cp <= 0xFFFFu) {
            char esc[6] = {'\\',
                           'u',
                           hex_digits[(cp >> 12) & 0xFu],
                           hex_digits[(cp >> 8) & 0xFu],
                           hex_digits[(cp >> 4) & 0xFu],
                           hex_digits[cp & 0xFu]};
            sink.append(esc, 6);
          }
          else {
            char esc[10] = {'\\',
                            'U',
                            hex_digits[(cp >> 28) & 0xFu],
                            hex_digits[(cp >> 24) & 0xFu],
                            hex_digits[(cp >> 20) & 0xFu],
                            hex_digits[(cp >> 16) & 0xFu],
                            hex_digits[(cp >> 12) & 0xFu],
                            hex_digits[(cp >> 8) & 0xFu],
                            hex_digits[(cp >> 4) & 0xFu],
                            hex_digits[cp & 0xFu]};
            sink.append(esc, 10);
          }
          p += adv;
          run_start = p;
          continue;
        }
        break;
    }
    ++p;
    run_start = p;
  }
  if (p > run_start) {
    sink.append(run_start, static_cast<size_t>(p - run_start));
  }
  sink.push_back('"');
}

inline void write_toml_key_sv(codec::string_sink& sink, std::string_view sv,
                              bool escape_unicode) {
  if (is_toml_bare_key(sv)) {
    sink.append(sv);
  }
  else {
    write_toml_basic_string(sink, sv, escape_unicode);
  }
}

template <typename K>
[[nodiscard]] inline expected<void, error> write_toml_map_key(
    codec::string_sink& sink, const K& key, const write_options& opts) {
  using U = std::remove_cvref_t<K>;
  if constexpr (string_like<U>) {
    write_toml_key_sv(sink, std::string_view{key}, opts.escape_unicode);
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
                        "failed to format TOML map key");
    }
    write_toml_key_sv(
        sink, std::string_view(buf, static_cast<size_t>(ptr - buf)),
        opts.escape_unicode);
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (opts.write_enum_as_string) {
      if (auto name = refl::enum_to_name(key)) {
        write_toml_key_sv(sink, *name, opts.escape_unicode);
        return {};
      }
    }
    return write_toml_map_key(sink, static_cast<std::underlying_type_t<U>>(key),
                              opts);
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported TOML map key type");
    return make_error(errc::unsupported_type, 0, "unsupported TOML map key");
  }
}

enum class entry_kind : uint8_t {
  omit,
  inline_val,
  subtable,
  array_of_tables,
};

template <typename T>
struct unwrap_optional_elem {
  using type = std::remove_cvref_t<T>;
};

template <typename T>
  requires smart_ptr_type<T>
struct unwrap_optional_elem<T> {
  using type = typename unwrap_optional_elem<
      typename std::remove_cvref_t<T>::element_type>::type;
};

template <typename T>
struct unwrap_optional_elem<std::optional<T>> {
  using type = typename unwrap_optional_elem<T>::type;
};

template <typename E>
consteval bool is_table_like_elem() noexcept {
  using U = typename unwrap_optional_elem<E>::type;
  return !codec::has_custom_writer<U, format, codec::string_sink,
                                   write_options> &&
         !toml_datetime_type<U> &&
         (refl::reflectable<U> || map_container<U>);
}

template <typename T>
[[nodiscard]] bool is_omitted_inline_entry(const T& val) noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (optional_type<U> || smart_ptr_type<U>) {
    return !val || is_omitted_inline_entry(*val);
  }
  else if constexpr (variant_type<U>) {
    if (val.valueless_by_exception()) [[unlikely]] {
      return false;
    }
    return std::visit(
        [](const auto& alt) -> bool {
          if constexpr (std::same_as<std::remove_cvref_t<decltype(alt)>,
                                     std::monostate>) {
            return true;
          }
          else {
            return is_omitted_inline_entry(alt);
          }
        },
        val);
  }
  else {
    return false;
  }
}

template <typename T>
[[nodiscard]] expected<entry_kind, error> classify_entry(
    const T& val, const write_options& opts) noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (codec::has_custom_writer<U, format, codec::string_sink,
                                         write_options>) {
    return entry_kind::inline_val;
  }
  else if constexpr (toml_datetime_type<U>) {
    return entry_kind::inline_val;
  }
  else if constexpr (optional_type<U> || smart_ptr_type<U>) {
    if (!val) {
      return entry_kind::omit;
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
            return entry_kind::omit;
          }
          else {
            return classify_entry(alt, opts);
          }
        },
        val);
  }
  else if constexpr (refl::reflectable<U> || map_container<U>) {
    return opts.prefer_inline_tables ? entry_kind::inline_val
                                     : entry_kind::subtable;
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U>) {
    if (opts.prefer_inline_tables) {
      return entry_kind::inline_val;
    }
    if constexpr (std::same_as<U, std::vector<bool>>) {
      return entry_kind::inline_val;
    }
    else {
      using elem_t = std::remove_cvref_t<decltype(*std::begin(val))>;
      if constexpr (is_table_like_elem<elem_t>()) {
        if (std::begin(val) == std::end(val)) {
          return entry_kind::inline_val;
        }
        return entry_kind::array_of_tables;
      }
      else {
        return entry_kind::inline_val;
      }
    }
  }
  else {
    return entry_kind::inline_val;
  }
}

struct write_state {
  std::string path_buf{};
  bool has_output{false};
};

template <typename T>
[[nodiscard]] expected<void, error> write_toml_inline_value(
    codec::string_sink& sink, const T& val, const write_options& opts);

template <typename T>
[[nodiscard]] expected<void, error> write_toml_table_body(
    codec::string_sink& sink, const T& val, const write_options& opts,
    write_state& st);

template <typename T>
[[nodiscard]] expected<void, error> write_toml_inline_value(
    codec::string_sink& sink, const T& val, const write_options& opts) {
  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_writer<U, format, codec::string_sink,
                                         write_options>) {
    return codec::invoke_custom_writer<format>(val, sink, opts);
  }
  else if constexpr (toml_datetime_type<U>) {
    return write_datetime(sink, val);
  }
  else if constexpr (std::same_as<U, std::nullptr_t>) {
    return make_error(errc::unsupported_type, 0,
                      "TOML does not support null values");
  }
  else if constexpr (bool_type<U>) {
    sink.append(val ? "true" : "false", val ? 4 : 5);
    return {};
  }
  else if constexpr (std::same_as<U, char>) {
    write_toml_basic_string(sink, std::string_view(&val, 1),
                            opts.escape_unicode);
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
    const std::string_view sv(buf, static_cast<size_t>(ptr - buf));
    sink.append(sv);
    bool has_dot_or_exp = false;
    for (char c : sv) {
      if (c == '.' || c == 'e' || c == 'E') {
        has_dot_or_exp = true;
        break;
      }
    }
    if (!has_dot_or_exp) {
      sink.append(".0", 2);
    }
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (opts.write_enum_as_string) {
      if (auto name = refl::enum_to_name(val)) {
        write_toml_basic_string(sink, *name, opts.escape_unicode);
        return {};
      }
    }
    return write_toml_inline_value(
        sink, static_cast<std::underlying_type_t<U>>(val), opts);
  }
  else if constexpr (string_like<U>) {
    write_toml_basic_string(sink, std::string_view{val}, opts.escape_unicode);
    return {};
  }
  else if constexpr (optional_type<U> || smart_ptr_type<U>) {
    if (!val) {
      return make_error(errc::unsupported_type, 0,
                        "TOML arrays cannot contain empty optional or null");
    }
    return write_toml_inline_value(sink, *val, opts);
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
                              "TOML does not support std::monostate values");
          }
          else {
            return write_toml_inline_value(sink, alt, opts);
          }
        },
        val);
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U>) {
    sink.push_back('[');
    bool first = true;
    for (auto&& elem : val) {
      if (!first) {
        sink.append(", ", 2);
      }
      first = false;
      if constexpr (std::same_as<U, std::vector<bool>>) {
        const bool b = elem;
        if (auto r = write_toml_inline_value(sink, b, opts); !r) {
          return r;
        }
      }
      else {
        if (auto r = write_toml_inline_value(sink, elem, opts); !r) {
          return r;
        }
      }
    }
    sink.push_back(']');
    return {};
  }
  else if constexpr (pair_type<U>) {
    sink.push_back('[');
    if (auto r = write_toml_inline_value(sink, val.first, opts); !r) {
      return r;
    }
    sink.append(", ", 2);
    if (auto r = write_toml_inline_value(sink, val.second, opts); !r) {
      return r;
    }
    sink.push_back(']');
    return {};
  }
  else if constexpr (tuple_type<U>) {
    sink.push_back('[');
    constexpr size_t N = std::tuple_size_v<U>;
    if constexpr (N > 0) {
      expected<void, error> status{};
      [&]<size_t... Is>(std::index_sequence<Is...>) {
        auto step = [&](auto idx_c) -> bool {
          constexpr size_t I = decltype(idx_c)::value;
          if constexpr (I > 0) {
            sink.append(", ", 2);
          }
          auto r = write_toml_inline_value(sink, std::get<I>(val), opts);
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
    sink.push_back(']');
    return {};
  }
  else if constexpr (map_container<U>) {
    sink.push_back('{');
    bool first = true;
    for (const auto& [k, v] : val) {
      if constexpr (variant_type<typename U::mapped_type>) {
        if (v.valueless_by_exception()) [[unlikely]] {
          return make_error(errc::invalid_argument, 0,
                            "cannot serialize valueless std::variant");
        }
      }
      if (is_omitted_inline_entry(v)) {
        continue;
      }
      if (!first) {
        sink.append(", ", 2);
      }
      else {
        sink.push_back(' ');
      }
      first = false;
      if (auto kr = write_toml_map_key(sink, k, opts); !kr) {
        return kr;
      }
      sink.append(" = ", 3);
      if (auto vr = write_toml_inline_value(sink, v, opts); !vr) {
        return vr;
      }
    }
    if (!first) {
      sink.push_back(' ');
    }
    sink.push_back('}');
    return {};
  }
  else if constexpr (refl::reflectable<U>) {
    constexpr size_t N = refl::meta<U>::count;
    if constexpr (N == 0) {
      sink.append("{}", 2);
      return {};
    }
    else {
      sink.push_back('{');
      bool first = true;
      auto r = refl::for_each_field(
          val, [&](const auto& field, auto info) -> expected<void, error> {
            using F = std::remove_cvref_t<decltype(field)>;
            if constexpr (variant_type<F>) {
              if (field.valueless_by_exception()) [[unlikely]] {
                return make_error(errc::invalid_argument, 0,
                                  "cannot serialize valueless std::variant");
              }
            }
            if (is_omitted_inline_entry(field)) {
              return {};
            }
            if (!first) {
              sink.append(", ", 2);
            }
            else {
              sink.push_back(' ');
            }
            first = false;
            write_toml_key_sv(sink, info.name, opts.escape_unicode);
            sink.append(" = ", 3);
            return write_toml_inline_value(sink, field, opts);
          });
      if (!r) {
        return r;
      }
      if (!first) {
        sink.push_back(' ');
      }
      sink.push_back('}');
      return {};
    }
  }
  else {
    static_assert(sizeof(U) == 0, "type is not serializable to TOML");
    return make_error(errc::unsupported_type, 0,
                      "type is not serializable to TOML");
  }
}

template <typename K>
[[nodiscard]] inline expected<void, error> push_path_segment(
    std::string& path_buf, const K& key, const write_options& opts) {
  if (!path_buf.empty()) {
    path_buf.push_back('.');
  }
  codec::string_sink path_sink(path_buf);
  if (auto r = write_toml_map_key(path_sink, key, opts); !r) {
    return r;
  }
  path_sink.flush();
  return {};
}

template <typename T>
[[nodiscard]] expected<void, error> write_toml_subtable(
    codec::string_sink& sink, const T& val, const write_options& opts,
    write_state& st) {
  using U = std::remove_cvref_t<T>;
  if constexpr (optional_type<U> || smart_ptr_type<U>) {
    return write_toml_subtable(sink, *val, opts, st);
  }
  else if constexpr (variant_type<U>) {
    return std::visit(
        [&](const auto& alt) -> expected<void, error> {
          using A = std::remove_cvref_t<decltype(alt)>;
          if constexpr (std::same_as<A, std::monostate>) {
            return make_error(errc::unsupported_type, 0,
                              "cannot write std::monostate as TOML subtable");
          }
          else {
            return write_toml_subtable(sink, alt, opts, st);
          }
        },
        val);
  }
  else if constexpr (refl::reflectable<U> || map_container<U>) {
    if (opts.blank_line_between_tables && st.has_output) {
      sink.push_back('\n');
    }
    sink.push_back('[');
    sink.append(st.path_buf);
    sink.append("]\n", 2);
    st.has_output = true;
    return write_toml_table_body(sink, val, opts, st);
  }
  else {
    return make_error(errc::unsupported_type, 0, "expected table value");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_toml_aot(codec::string_sink& sink,
                                                   const T& val,
                                                   const write_options& opts,
                                                   write_state& st) {
  using U = std::remove_cvref_t<T>;
  if constexpr (optional_type<U> || smart_ptr_type<U>) {
    return write_toml_aot(sink, *val, opts, st);
  }
  else if constexpr (variant_type<U>) {
    return std::visit(
        [&](const auto& alt) -> expected<void, error> {
          using A = std::remove_cvref_t<decltype(alt)>;
          if constexpr (std::same_as<A, std::monostate>) {
            return make_error(errc::unsupported_type, 0,
                              "expected sequence of tables");
          }
          else {
            return write_toml_aot(sink, alt, opts, st);
          }
        },
        val);
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U>) {
    for (const auto& elem : val) {
      using E = std::remove_cvref_t<decltype(elem)>;
      if constexpr (optional_type<E> || smart_ptr_type<E>) {
        if (!elem) {
          return make_error(errc::unsupported_type, 0,
                            "TOML arrays cannot contain empty optional or null");
        }
      }
      if (opts.blank_line_between_tables && st.has_output) {
        sink.push_back('\n');
      }
      sink.append("[[", 2);
      sink.append(st.path_buf);
      sink.append("]]\n", 3);
      st.has_output = true;
      if constexpr (optional_type<E> || smart_ptr_type<E>) {
        if (auto r = write_toml_table_body(sink, *elem, opts, st); !r) {
          return r;
        }
      }
      else {
        if (auto r = write_toml_table_body(sink, elem, opts, st); !r) {
          return r;
        }
      }
    }
    return {};
  }
  else {
    return make_error(errc::unsupported_type, 0,
                      "expected sequence of tables");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_toml_table_body(
    codec::string_sink& sink, const T& val, const write_options& opts,
    write_state& st) {
  using U = std::remove_cvref_t<T>;
  if constexpr (refl::reflectable<U>) {
    constexpr size_t N = refl::meta<U>::count;
    if constexpr (N == 0) {
      return {};
    }
    else {
      // Pass 1: inline key = value entries
      auto r1 = refl::for_each_field(
          val, [&](const auto& field, auto info) -> expected<void, error> {
            auto kind_res = classify_entry(field, opts);
            if (!kind_res) {
              return unexpected<error>(std::move(kind_res).error());
            }
            if (*kind_res != entry_kind::inline_val) {
              return {};
            }
            write_toml_key_sv(sink, info.name, opts.escape_unicode);
            sink.append(" = ", 3);
            if (auto r = write_toml_inline_value(sink, field, opts); !r) {
              return r;
            }
            sink.push_back('\n');
            st.has_output = true;
            return {};
          });
      if (!r1) {
        return r1;
      }

      // Pass 2: [subtable] and [[array_of_tables]] entries
      return refl::for_each_field(
          val, [&](const auto& field, auto info) -> expected<void, error> {
            auto kind_res = classify_entry(field, opts);
            if (!kind_res) {
              return unexpected<error>(std::move(kind_res).error());
            }
            if (*kind_res != entry_kind::subtable &&
                *kind_res != entry_kind::array_of_tables) {
              return {};
            }
            const size_t saved_len = st.path_buf.size();
            if (auto pr = push_path_segment(st.path_buf, info.name, opts); !pr) {
              st.path_buf.resize(saved_len);
              return pr;
            }
            expected<void, error> r{};
            if (*kind_res == entry_kind::subtable) {
              r = write_toml_subtable(sink, field, opts, st);
            }
            else {
              r = write_toml_aot(sink, field, opts, st);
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
      if (*kind_res != entry_kind::inline_val) {
        continue;
      }
      if (auto kr = write_toml_map_key(sink, k, opts); !kr) {
        return kr;
      }
      sink.append(" = ", 3);
      if (auto r = write_toml_inline_value(sink, v, opts); !r) {
        return r;
      }
      sink.push_back('\n');
      st.has_output = true;
    }
    for (const auto& [k, v] : val) {
      auto kind_res = classify_entry(v, opts);
      if (!kind_res) {
        return unexpected<error>(std::move(kind_res).error());
      }
      if (*kind_res != entry_kind::subtable &&
          *kind_res != entry_kind::array_of_tables) {
        continue;
      }
      const size_t saved_len = st.path_buf.size();
      if (auto pr = push_path_segment(st.path_buf, k, opts); !pr) {
        st.path_buf.resize(saved_len);
        return pr;
      }
      expected<void, error> r{};
      if (*kind_res == entry_kind::subtable) {
        r = write_toml_subtable(sink, v, opts, st);
      }
      else {
        r = write_toml_aot(sink, v, opts, st);
      }
      st.path_buf.resize(saved_len);
      if (!r) {
        return r;
      }
    }
    return {};
  }
  else {
    return make_error(errc::type_mismatch, 0, "expected TOML table type");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_toml_root_unwrapped(
    codec::string_sink& sink, const T& val, const write_options& opts) {
  using U = std::remove_cvref_t<T>;
  if constexpr (codec::has_custom_writer<U, format, codec::string_sink,
                                         write_options>) {
    return codec::invoke_custom_writer<format>(val, sink, opts);
  }
  else if constexpr (optional_type<U> || smart_ptr_type<U>) {
    if (!val) {
      return make_error(errc::type_mismatch, 0,
                        "TOML root value cannot be empty");
    }
    return write_toml_root_unwrapped(sink, *val, opts);
  }
  else if constexpr (variant_type<U>) {
    if (val.valueless_by_exception()) [[unlikely]] {
      return make_error(errc::invalid_argument, 0,
                        "cannot serialize valueless std::variant");
    }
    return std::visit(
        [&](const auto& alt) -> expected<void, error> {
          return write_toml_root_unwrapped(sink, alt, opts);
        },
        val);
  }
  else if constexpr ((refl::reflectable<U> &&
                      !std::same_as<U, std::monostate>) ||
                     map_container<U>) {
    write_state st{};
    return write_toml_table_body(sink, val, opts, st);
  }
  else {
    return make_error(errc::type_mismatch, 0,
                      "TOML root value must be a struct or map");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_toml_root(codec::string_sink& sink,
                                                    const T& val,
                                                    const write_options& opts) {
  using U = std::remove_cvref_t<T>;
  static_assert(
      codec::has_custom_writer<U, format, codec::string_sink, write_options> ||
          refl::reflectable<U> || map_container<U> || optional_type<U> ||
          smart_ptr_type<U> || variant_type<U>,
      "TOML root value must be a struct, map, or custom_codec type");
  return write_toml_root_unwrapped(sink, val, opts);
}

}  // namespace iguana::toml::detail
