#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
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
#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/json/options.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"

namespace iguana::json::detail {

inline constexpr char hex_digits[] = "0123456789abcdef";

[[nodiscard]] IGUANA_FORCE_INLINE bool swar_needs_escape(
    uint64_t word, bool escape_unicode) noexcept {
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
  uint64_t test = ctrl | has_q | has_s;
  if (escape_unicode) {
    test |= (word & high_bits);
  }
  return test != 0;
}

[[nodiscard]] inline bool needs_json_escape(std::string_view sv,
                                            bool escape_unicode) noexcept {
  const char* p = sv.data();
  size_t n = sv.size();
  while (n >= 8) {
    uint64_t word = 0;
    std::memcpy(&word, p, 8);
    if (swar_needs_escape(word, escape_unicode)) {
      return true;
    }
    p += 8;
    n -= 8;
  }
  for (size_t i = 0; i < n; ++i) {
    const unsigned char c = static_cast<unsigned char>(p[i]);
    if (c < 0x20u || c == '"' || c == '\\' ||
        (escape_unicode && c >= 0x80u)) {
      return true;
    }
  }
  return false;
}

inline void write_escaped_bytes(codec::string_sink& sink, std::string_view sv,
                                bool escape_unicode) {
  const char* p = sv.data();
  const char* end = p + sv.size();
  const char* run_start = p;
  while (p < end) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c >= 0x20u && c != '"' && c != '\\' &&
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
      default: {
        if (c < 0x20u) {
          char esc[6] = {'\\', 'u', '0', '0', hex_digits[(c >> 4) & 0xFu],
                         hex_digits[c & 0xFu]};
          sink.append(esc, 6);
        }
        else {
          // UTF-8 decode to \uXXXX / surrogate pair when escape_unicode == true
          uint32_t cp = 0;
          size_t adv = 1;
          if ((c & 0xE0u) == 0xC0u && p + 1 < end) {
            cp = ((c & 0x1Fu) << 6) |
                 (static_cast<unsigned char>(p[1]) & 0x3Fu);
            adv = 2;
          }
          else if ((c & 0xF0u) == 0xE0u && p + 2 < end) {
            cp = ((c & 0x0Fu) << 12) |
                 ((static_cast<unsigned char>(p[1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(p[2]) & 0x3Fu);
            adv = 3;
          }
          else if ((c & 0xF8u) == 0xF0u && p + 3 < end) {
            cp = ((c & 0x07u) << 18) |
                 ((static_cast<unsigned char>(p[1]) & 0x3Fu) << 12) |
                 ((static_cast<unsigned char>(p[2]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(p[3]) & 0x3Fu);
            adv = 4;
          }
          else {
            cp = c;
          }
          auto emit_u16 = [&](uint16_t u) {
            char esc[6] = {'\\',
                           'u',
                           hex_digits[(u >> 12) & 0xFu],
                           hex_digits[(u >> 8) & 0xFu],
                           hex_digits[(u >> 4) & 0xFu],
                           hex_digits[u & 0xFu]};
            sink.append(esc, 6);
          };
          if (cp <= 0xFFFFu) {
            emit_u16(static_cast<uint16_t>(cp));
          }
          else {
            cp -= 0x10000u;
            emit_u16(static_cast<uint16_t>(0xD800u + (cp >> 10)));
            emit_u16(static_cast<uint16_t>(0xDC00u + (cp & 0x3FFu)));
          }
          p += adv;
          run_start = p;
          continue;
        }
        break;
      }
    }
    ++p;
    run_start = p;
  }
  if (p > run_start) {
    sink.append(run_start, static_cast<size_t>(p - run_start));
  }
}

inline void write_json_string(codec::string_sink& sink, std::string_view sv,
                              bool escape_unicode) {
  if (sv.empty()) {
    sink.append("\"\"", 2);
    return;
  }
  if (!needs_json_escape(sv, escape_unicode)) [[likely]] {
    if (sv.size() + 2 <= 512u) [[likely]] {
      char* p = sink.ensure(sv.size() + 2u);
      p[0] = '"';
      std::memcpy(p + 1, sv.data(), sv.size());
      p[sv.size() + 1] = '"';
      sink.advance(sv.size() + 2u);
    }
    else {
      sink.push_back('"');
      sink.append(sv);
      sink.push_back('"');
    }
    return;
  }
  sink.push_back('"');
  write_escaped_bytes(sink, sv, escape_unicode);
  sink.push_back('"');
}

[[nodiscard]] inline bool is_valid_json5_ident(std::string_view sv) noexcept {
  if (sv.empty()) {
    return false;
  }
  auto is_ascii_ident_start = [](unsigned char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
           c == '$';
  };
  auto is_ascii_ident_cont = [&](unsigned char c) noexcept {
    return is_ascii_ident_start(c) || (c >= '0' && c <= '9');
  };
  const unsigned char c0 = static_cast<unsigned char>(sv[0]);
  if (c0 < 0x80u && !is_ascii_ident_start(c0)) {
    return false;
  }
  for (size_t i = 1; i < sv.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(sv[i]);
    if (c < 0x80u && !is_ascii_ident_cont(c)) {
      return false;
    }
  }
  return true;
}

inline void write_json5_string(codec::string_sink& sink, std::string_view sv,
                               char quote_char, bool escape_unicode) {
  if (quote_char == '"') {
    write_json_string(sink, sv, escape_unicode);
    return;
  }
  sink.push_back('\'');
  const char* p = sv.data();
  const char* end = p + sv.size();
  while (p < end) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c >= 0x20u && c != '\'' && c != '\\' &&
        (!escape_unicode || c < 0x80u)) {
      sink.push_back(static_cast<char>(c));
      ++p;
      continue;
    }
    switch (c) {
      case '\'':
        sink.append("\\'", 2);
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
        if (c < 0x20u) {
          char esc[6] = {'\\', 'u', '0', '0', hex_digits[(c >> 4) & 0xFu],
                         hex_digits[c & 0xFu]};
          sink.append(esc, 6);
        }
        else {
          uint32_t cp = 0;
          size_t adv = 1;
          if ((c & 0xE0u) == 0xC0u && p + 1 < end) {
            cp = ((c & 0x1Fu) << 6) |
                 (static_cast<unsigned char>(p[1]) & 0x3Fu);
            adv = 2;
          }
          else if ((c & 0xF0u) == 0xE0u && p + 2 < end) {
            cp = ((c & 0x0Fu) << 12) |
                 ((static_cast<unsigned char>(p[1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(p[2]) & 0x3Fu);
            adv = 3;
          }
          else if ((c & 0xF8u) == 0xF0u && p + 3 < end) {
            cp = ((c & 0x07u) << 18) |
                 ((static_cast<unsigned char>(p[1]) & 0x3Fu) << 12) |
                 ((static_cast<unsigned char>(p[2]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(p[3]) & 0x3Fu);
            adv = 4;
          }
          else {
            cp = c;
          }
          auto emit_u16 = [&](uint16_t u) {
            char esc[6] = {'\\',
                           'u',
                           hex_digits[(u >> 12) & 0xFu],
                           hex_digits[(u >> 8) & 0xFu],
                           hex_digits[(u >> 4) & 0xFu],
                           hex_digits[u & 0xFu]};
            sink.append(esc, 6);
          };
          if (cp <= 0xFFFFu) {
            emit_u16(static_cast<uint16_t>(cp));
          }
          else {
            cp -= 0x10000u;
            emit_u16(static_cast<uint16_t>(0xD800u + (cp >> 10)));
            emit_u16(static_cast<uint16_t>(0xDC00u + (cp & 0x3FFu)));
          }
          p += adv;
          continue;
        }
        break;
    }
    ++p;
  }
  sink.push_back('\'');
}

consteval size_t escaped_key_len(std::string_view name) noexcept {
  size_t n = 0;
  for (unsigned char c : name) {
    if (c == '"' || c == '\\' || c == '\b' || c == '\f' || c == '\n' ||
        c == '\r' || c == '\t') {
      n += 2;
    }
    else if (c < 0x20u) {
      n += 6;
    }
    else {
      ++n;
    }
  }
  return n;
}

template <typename T, size_t I>
consteval auto make_compact_field_key() noexcept {
  constexpr std::string_view name = refl::meta<T>::names[I];
  constexpr size_t esc_len = escaped_key_len(name);
  // 1 ('{' or ',') + 1 ('"') + esc_len + 2 ('":')
  std::array<char, esc_len + 4> arr{};
  size_t pos = 0;
  arr[pos++] = (I == 0) ? '{' : ',';
  arr[pos++] = '"';
  for (unsigned char c : name) {
    switch (c) {
      case '"':
        arr[pos++] = '\\';
        arr[pos++] = '"';
        break;
      case '\\':
        arr[pos++] = '\\';
        arr[pos++] = '\\';
        break;
      case '\b':
        arr[pos++] = '\\';
        arr[pos++] = 'b';
        break;
      case '\f':
        arr[pos++] = '\\';
        arr[pos++] = 'f';
        break;
      case '\n':
        arr[pos++] = '\\';
        arr[pos++] = 'n';
        break;
      case '\r':
        arr[pos++] = '\\';
        arr[pos++] = 'r';
        break;
      case '\t':
        arr[pos++] = '\\';
        arr[pos++] = 't';
        break;
      default:
        if (c < 0x20u) {
          arr[pos++] = '\\';
          arr[pos++] = 'u';
          arr[pos++] = '0';
          arr[pos++] = '0';
          arr[pos++] = hex_digits[(c >> 4) & 0xFu];
          arr[pos++] = hex_digits[c & 0xFu];
        }
        else {
          arr[pos++] = static_cast<char>(c);
        }
        break;
    }
  }
  arr[pos++] = '"';
  arr[pos++] = ':';
  return arr;
}

template <typename T, size_t I>
inline constexpr auto compact_field_key = make_compact_field_key<T, I>();

inline void write_indent(codec::string_sink& sink, uint32_t depth,
                         uint8_t indent_step) {
  sink.push_back('\n');
  sink.append_chars(static_cast<size_t>(depth) * indent_step, ' ');
}

template <bool IsJson5 = false, typename Format = format, typename Opts = write_options,
          typename T = int>
[[nodiscard]] expected<void, error> write_json_value_ex(
    codec::string_sink& sink, const T& val, const Opts& opts, uint32_t depth);

template <bool IsJson5, typename Opts>
inline void write_string_with_opts(codec::string_sink& sink,
                                   std::string_view sv, const Opts& opts) {
  if constexpr (IsJson5) {
    write_json5_string(sink, sv, opts.single_quotes ? '\'' : '"',
                       opts.escape_unicode);
  }
  else {
    write_json_string(sink, sv, opts.escape_unicode);
  }
}

template <bool IsJson5, typename Opts>
inline void write_key_with_opts(codec::string_sink& sink, std::string_view key,
                                const Opts& opts) {
  if constexpr (IsJson5) {
    if (opts.unquoted_keys && is_valid_json5_ident(key)) {
      sink.append(key);
      return;
    }
  }
  write_string_with_opts<IsJson5>(sink, key, opts);
}

template <bool IsJson5, typename Opts, typename K>
[[nodiscard]] inline expected<void, error> write_json_map_key_ex(
    codec::string_sink& sink, const K& key, const Opts& opts) {
  using U = std::remove_cvref_t<K>;
  if constexpr (string_like<U>) {
    write_key_with_opts<IsJson5>(sink, std::string_view{key}, opts);
    return {};
  }
  else if constexpr (integral_type<U>) {
    char* p = sink.ensure(36);
    char q = '"';
    if constexpr (IsJson5) {
      q = opts.single_quotes ? '\'' : '"';
    }
    p[0] = q;
    char* end = iguana::detail::fast_itoa(p + 1, key);
    *end++ = q;
    sink.advance(static_cast<size_t>(end - p));
    return {};
  }
  else if constexpr (arithmetic_type<U>) {
    char* p = sink.ensure(64);
    auto [ptr, ec] = iguana::detail::to_chars(p + 1, p + 63, key);
    if (ec != std::errc{}) [[unlikely]] {
      return make_error(errc::invalid_number, 0, "failed to format map key");
    }
    char q = '"';
    if constexpr (IsJson5) {
      q = opts.single_quotes ? '\'' : '"';
    }
    p[0] = q;
    *ptr++ = q;
    sink.advance(static_cast<size_t>(ptr - p));
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (opts.write_enum_as_string) {
      if (auto name = refl::enum_to_name(key)) {
        write_key_with_opts<IsJson5>(sink, *name, opts);
        return {};
      }
    }
    return write_json_map_key_ex<IsJson5>(
        sink, static_cast<std::underlying_type_t<U>>(key), opts);
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported JSON map key type");
    return make_error(errc::unsupported_type, 0, "unsupported map key type");
  }
}

template <bool IsJson5, typename Format, typename Opts, typename T>
[[nodiscard]] expected<void, error> write_json_value_ex(
    codec::string_sink& sink, const T& val, const Opts& opts, uint32_t depth) {
  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_writer<U, Format, codec::string_sink, Opts>) {
    return codec::invoke_custom_writer<Format>(val, sink, opts);
  }
  else if constexpr (std::same_as<U, std::nullptr_t>) {
    sink.append("null", 4);
    return {};
  }
  else if constexpr (bool_type<U>) {
    if (val) {
      sink.append("true", 4);
    }
    else {
      sink.append("false", 5);
    }
    return {};
  }
  else if constexpr (std::same_as<U, char>) {
    write_string_with_opts<IsJson5>(sink, std::string_view(&val, 1), opts);
    return {};
  }
  else if constexpr (integral_type<U>) {
    char* p = sink.ensure(32);
    char* end = iguana::detail::fast_itoa(p, val);
    sink.advance(static_cast<size_t>(end - p));
    return {};
  }
  else if constexpr (floating_type<U>) {
    if (!std::isfinite(val)) [[unlikely]] {
      if constexpr (IsJson5) {
        if (opts.allow_nan_inf) {
          if (std::isnan(val)) {
            sink.append("NaN", 3);
          }
          else if (val < 0) {
            sink.append("-Infinity", 9);
          }
          else {
            sink.append("Infinity", 8);
          }
          return {};
        }
        return make_error(errc::invalid_number, 0,
                          "NaN and Infinity disabled in JSON5 options");
      }
      else {
        if (opts.allow_nan_inf_as_null) {
          sink.append("null", 4);
          return {};
        }
        return make_error(errc::invalid_number, 0,
                          "NaN and Infinity are not valid JSON numbers");
      }
    }
    char* p = sink.ensure(64);
    auto [ptr, ec] = iguana::detail::to_chars(p, p + 64, val);
    if (ec != std::errc{}) [[unlikely]] {
      return make_error(errc::invalid_number, 0,
                        "failed to format floating-point number");
    }
    sink.advance(static_cast<size_t>(ptr - p));
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (opts.write_enum_as_string) {
      if (auto name = refl::enum_to_name(val)) {
        write_string_with_opts<IsJson5>(sink, *name, opts);
        return {};
      }
    }
    return write_json_value_ex<IsJson5, Format>(
        sink, static_cast<std::underlying_type_t<U>>(val), opts, depth);
  }
  else if constexpr (string_like<U>) {
    write_string_with_opts<IsJson5>(sink, std::string_view{val}, opts);
    return {};
  }
  else if constexpr (optional_type<U>) {
    if (!val.has_value()) {
      sink.append("null", 4);
      return {};
    }
    return write_json_value_ex<IsJson5, Format>(sink, *val, opts, depth);
  }
  else if constexpr (smart_ptr_type<U>) {
    if (!val) {
      sink.append("null", 4);
      return {};
    }
    return write_json_value_ex<IsJson5, Format>(sink, *val, opts, depth);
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
            sink.append("null", 4);
            return {};
          }
          else {
            return write_json_value_ex<IsJson5, Format>(sink, alt, opts, depth);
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
        sink.push_back(',');
      }
      first = false;
      if (opts.pretty) {
        write_indent(sink, depth + 1, opts.indent);
      }
      expected<void, error> res{};
      if constexpr (std::same_as<U, std::vector<bool>>) {
        const bool b = elem;
        res = write_json_value_ex<IsJson5, Format>(sink, b, opts, depth + 1);
      }
      else {
        res = write_json_value_ex<IsJson5, Format>(sink, elem, opts, depth + 1);
      }
      if (!res) {
        return res;
      }
    }
    if (!first) {
      if constexpr (IsJson5) {
        if (opts.pretty && opts.trailing_commas) {
          sink.push_back(',');
        }
      }
      if (opts.pretty) {
        write_indent(sink, depth, opts.indent);
      }
    }
    sink.push_back(']');
    return {};
  }
  else if constexpr (map_container<U>) {
    sink.push_back('{');
    bool first = true;
    for (const auto& [k, v] : val) {
      if (!first) {
        sink.push_back(',');
      }
      first = false;
      if (opts.pretty) {
        write_indent(sink, depth + 1, opts.indent);
      }
      auto kres = write_json_map_key_ex<IsJson5>(sink, k, opts);
      if (!kres) {
        return kres;
      }
      sink.push_back(':');
      if (opts.pretty) {
        sink.push_back(' ');
      }
      auto vres = write_json_value_ex<IsJson5, Format>(sink, v, opts,
                                                       depth + 1);
      if (!vres) {
        return vres;
      }
    }
    if (!first) {
      if constexpr (IsJson5) {
        if (opts.pretty && opts.trailing_commas) {
          sink.push_back(',');
        }
      }
      if (opts.pretty) {
        write_indent(sink, depth, opts.indent);
      }
    }
    sink.push_back('}');
    return {};
  }
  else if constexpr (pair_type<U>) {
    sink.push_back('[');
    if (opts.pretty) {
      write_indent(sink, depth + 1, opts.indent);
    }
    auto r1 = write_json_value_ex<IsJson5, Format>(sink, val.first, opts,
                                                   depth + 1);
    if (!r1) {
      return r1;
    }
    sink.push_back(',');
    if (opts.pretty) {
      write_indent(sink, depth + 1, opts.indent);
    }
    auto r2 = write_json_value_ex<IsJson5, Format>(sink, val.second, opts,
                                                   depth + 1);
    if (!r2) {
      return r2;
    }
    if constexpr (IsJson5) {
      if (opts.pretty && opts.trailing_commas) {
        sink.push_back(',');
      }
    }
    if (opts.pretty) {
      write_indent(sink, depth, opts.indent);
    }
    sink.push_back(']');
    return {};
  }
  else if constexpr (tuple_type<U>) {
    sink.push_back('[');
    constexpr size_t N = std::tuple_size_v<U>;
    expected<void, error> status{};
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto step = [&](auto idx_c) -> bool {
        constexpr size_t I = decltype(idx_c)::value;
        if constexpr (I > 0) {
          sink.push_back(',');
        }
        if (opts.pretty) {
          write_indent(sink, depth + 1, opts.indent);
        }
        auto r = write_json_value_ex<IsJson5, Format>(sink, std::get<I>(val),
                                                      opts, depth + 1);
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
    if constexpr (N > 0) {
      if constexpr (IsJson5) {
        if (opts.pretty && opts.trailing_commas) {
          sink.push_back(',');
        }
      }
      if (opts.pretty) {
        write_indent(sink, depth, opts.indent);
      }
    }
    sink.push_back(']');
    return {};
  }
  else if constexpr (refl::reflectable<U>) {
    constexpr size_t N = refl::meta<U>::count;
    if constexpr (N == 0) {
      sink.append("{}", 2);
      return {};
    }
    else if (!opts.pretty) {
      if constexpr (!IsJson5) {
        auto status = refl::for_each_field(
            val, [&](const auto& field, auto info) -> expected<void, error> {
              constexpr size_t I = decltype(info)::index;
              constexpr auto& key_arr = compact_field_key<U, I>;
              sink.append(key_arr.data(), key_arr.size());
              return write_json_value_ex<false, Format>(sink, field, opts,
                                                        depth + 1);
            });
        if (!status) {
          return status;
        }
        sink.push_back('}');
        return {};
      }
      else {
        sink.push_back('{');
        auto status = refl::for_each_field(
            val, [&](const auto& field, auto info) -> expected<void, error> {
              constexpr size_t I = decltype(info)::index;
              if constexpr (I > 0) {
                sink.push_back(',');
              }
              write_key_with_opts<true>(sink, info.name, opts);
              sink.push_back(':');
              return write_json_value_ex<true, Format>(sink, field, opts,
                                                       depth + 1);
            });
        if (!status) {
          return status;
        }
        sink.push_back('}');
        return {};
      }
    }
    else {
      sink.push_back('{');
      auto status = refl::for_each_field(
          val, [&](const auto& field, auto info) -> expected<void, error> {
            constexpr size_t I = decltype(info)::index;
            if constexpr (I > 0) {
              sink.push_back(',');
            }
            write_indent(sink, depth + 1, opts.indent);
            write_key_with_opts<IsJson5>(sink, info.name, opts);
            sink.append(": ", 2);
            return write_json_value_ex<IsJson5, Format>(sink, field, opts,
                                                        depth + 1);
          });
      if (!status) {
        return status;
      }
      if constexpr (IsJson5) {
        if (opts.trailing_commas) {
          sink.push_back(',');
        }
      }
      write_indent(sink, depth, opts.indent);
      sink.push_back('}');
      return {};
    }
  }
  else {
    static_assert(sizeof(U) == 0, "type is not serializable to JSON");
    return make_error(errc::unsupported_type, 0,
                      "type is not serializable to JSON");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_json_value(codec::string_sink& sink,
                                                     const T& val,
                                                     const write_options& opts,
                                                     uint32_t depth) {
  return write_json_value_ex<false, format>(sink, val, opts, depth);
}

}  // namespace iguana::json::detail
