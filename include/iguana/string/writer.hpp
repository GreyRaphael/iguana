#pragma once

#include <charconv>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <variant>
#include <vector>

#include "iguana/codec/codec.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/attrs.hpp"
#include "iguana/core/charconv.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/string/options.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"
#include "refl/type_name.hpp"

namespace iguana::string::detail {

inline constexpr char hex_digits[] = "0123456789abcdef";

template <typename T>
concept contiguous_byte_range =
    (sequence_container<T> || fixed_array_type<T>) &&
    std::ranges::contiguous_range<std::remove_cvref_t<T>> &&
    std::ranges::sized_range<std::remove_cvref_t<T>> &&
    std::same_as<std::remove_cv_t<std::ranges::range_value_t<std::remove_cvref_t<T>>>,
                 std::byte>;

inline void write_indent(codec::string_sink& sink, uint32_t depth,
                         uint8_t indent_step) {
  sink.push_back('\n');
  sink.append_chars(static_cast<size_t>(depth) * indent_step, ' ');
}

IGUANA_FORCE_INLINE void write_hex_byte(codec::string_sink& sink,
                                        unsigned char b) {
  char* p = sink.ensure(2);
  p[0] = hex_digits[(b >> 4) & 0xFu];
  p[1] = hex_digits[b & 0xFu];
  sink.advance(2);
}

template <integral_type Int>
IGUANA_FORCE_INLINE void write_int(codec::string_sink& sink, Int val) {
  char* p = sink.ensure(32);
  char* end = iguana::detail::fast_itoa(p, val);
  sink.advance(static_cast<size_t>(end - p));
}

template <floating_type Float>
inline void write_float(codec::string_sink& sink, Float val) {
  if (std::isnan(val)) {
    sink.append("nan", 3);
    return;
  }
  if (std::isinf(val)) {
    if (val < 0) {
      sink.append("-inf", 4);
    }
    else {
      sink.append("inf", 3);
    }
    return;
  }
  char* p = sink.ensure(64);
  if constexpr (requires { std::to_chars(p, p + 64, val); }) {
    auto [ptr, ec] = std::to_chars(p, p + 64, val);
    if (ec == std::errc{}) {
      sink.advance(static_cast<size_t>(ptr - p));
      return;
    }
  }
  const int n = std::snprintf(p, 64, sizeof(Float) <= 4 ? "%.9g" : "%.17g",
                              static_cast<double>(val));
  if (n > 0) {
    const size_t len = static_cast<size_t>(n);
    sink.advance(len < 64u ? len : 63u);
  }
}

inline void write_ptr_hex(codec::string_sink& sink, const volatile void* ptr) {
  if (!ptr) {
    sink.append("nullptr", 7);
    return;
  }
  sink.append("0x", 2);
  std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(ptr);
  char buf[sizeof(std::uintptr_t) * 2];
  size_t pos = sizeof(buf);
  do {
    buf[--pos] = hex_digits[addr & 0xFu];
    addr >>= 4;
  } while (addr != 0);
  sink.append(buf + pos, sizeof(buf) - pos);
}

inline std::string_view trim_fixed_z(const char* data, size_t len) noexcept {
  std::string_view sv(data, len);
  if (const size_t nul = sv.find('\0'); nul != std::string_view::npos) {
    sv = sv.substr(0, nul);
  }
  return sv;
}

inline void write_char_literal(codec::string_sink& sink, char ch) {
  sink.push_back('\'');
  switch (ch) {
    case '\n':
      sink.append("\\n", 2);
      break;
    case '\r':
      sink.append("\\r", 2);
      break;
    case '\t':
      sink.append("\\t", 2);
      break;
    case '\\':
      sink.append("\\\\", 2);
      break;
    case '\'':
      sink.append("\\'", 2);
      break;
    default: {
      const unsigned char uc = static_cast<unsigned char>(ch);
      if (uc < 0x20u || uc >= 0x7fu) {
        sink.append("\\x", 2);
        write_hex_byte(sink, uc);
      }
      else {
        sink.push_back(ch);
      }
      break;
    }
  }
  sink.push_back('\'');
}

inline void write_escaped_text(codec::string_sink& sink, std::string_view sv) {
  const char* p = sv.data();
  const char* end = p + sv.size();
  const char* run_start = p;
  while (p < end) {
    const unsigned char uc = static_cast<unsigned char>(*p);
    if (uc >= 0x20u && uc != 0x7fu && uc != '"' && uc != '\\') {
      ++p;
      continue;
    }
    if (p > run_start) {
      sink.append(run_start, static_cast<size_t>(p - run_start));
    }
    switch (uc) {
      case '"':
        sink.append("\\\"", 2);
        break;
      case '\\':
        sink.append("\\\\", 2);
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
      case '\0':
        sink.append("\\0", 2);
        break;
      default:
        sink.append("\\x", 2);
        write_hex_byte(sink, uc);
        break;
    }
    ++p;
    run_start = p;
  }
  if (p > run_start) {
    sink.append(run_start, static_cast<size_t>(p - run_start));
  }
}

inline void write_text_string(codec::string_sink& sink, std::string_view sv,
                              const write_options& opts) {
  if (opts.quote_strings) {
    sink.push_back('"');
  }
  if (opts.escape_strings) {
    write_escaped_text(sink, sv);
  }
  else {
    sink.append(sv);
  }
  if (opts.quote_strings) {
    sink.push_back('"');
  }
}

inline void write_binary_preview(codec::string_sink& sink, const void* data,
                                 size_t len, size_t max_bytes) {
  sink.append("<bin:", 5);
  write_int(sink, len);
  sink.append(" bytes", 6);
  if (len > 0 && max_bytes > 0) {
    sink.push_back(' ');
    const size_t shown = len < max_bytes ? len : max_bytes;
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < shown; ++i) {
      write_hex_byte(sink, bytes[i]);
    }
    if (len > shown) {
      sink.append("...", 3);
    }
  }
  sink.push_back('>');
}

inline void write_truncation_marker(codec::string_sink& sink, size_t shown,
                                    size_t total, bool has_total,
                                    const write_options& opts, uint32_t depth) {
  if (shown > 0) {
    sink.push_back(',');
  }
  if (opts.pretty) {
    write_indent(sink, depth + 1, opts.indent);
  }
  else if (shown > 0) {
    sink.push_back(' ');
  }
  sink.append("... (+", 6);
  if (has_total) {
    write_int(sink, total - shown);
    sink.append(" more)", 6);
  }
  else {
    sink.append("more)", 5);
  }
}

template <typename T>
[[nodiscard]] expected<void, error> write_string_value(
    codec::string_sink& sink, const T& val, const write_options& opts,
    uint32_t depth, bool is_root);

template <typename Range>
[[nodiscard]] expected<void, error> write_sequence_like(
    codec::string_sink& sink, const Range& val, const write_options& opts,
    uint32_t depth) {
  using U = std::remove_cvref_t<Range>;
  sink.push_back('[');
  size_t count = 0;
  bool truncated = false;
  for (auto&& elem : val) {
    if (opts.max_elements > 0 && count == opts.max_elements) {
      truncated = true;
      break;
    }
    if (count > 0) {
      sink.push_back(',');
      if (!opts.pretty) {
        sink.push_back(' ');
      }
    }
    if (opts.pretty) {
      write_indent(sink, depth + 1, opts.indent);
    }
    expected<void, error> res{};
    if constexpr (std::same_as<U, std::vector<bool>>) {
      const bool b = elem;
      res = write_string_value(sink, b, opts, depth + 1, false);
    }
    else {
      res = write_string_value(sink, elem, opts, depth + 1, false);
    }
    if (!res) {
      return res;
    }
    ++count;
  }
  if (truncated) {
    if constexpr (std::ranges::sized_range<U>) {
      write_truncation_marker(sink, count, std::ranges::size(val), true, opts,
                              depth);
    }
    else {
      write_truncation_marker(sink, count, 0, false, opts, depth);
    }
  }
  if ((count > 0 || truncated) && opts.pretty) {
    write_indent(sink, depth, opts.indent);
  }
  sink.push_back(']');
  return {};
}

template <typename Map>
[[nodiscard]] expected<void, error> write_map_like(codec::string_sink& sink,
                                                   const Map& val,
                                                   const write_options& opts,
                                                   uint32_t depth) {
  using U = std::remove_cvref_t<Map>;
  sink.push_back('{');
  size_t count = 0;
  bool truncated = false;
  for (const auto& [k, v] : val) {
    if (opts.max_elements > 0 && count == opts.max_elements) {
      truncated = true;
      break;
    }
    if (count > 0) {
      sink.push_back(',');
      if (!opts.pretty) {
        sink.push_back(' ');
      }
    }
    if (opts.pretty) {
      write_indent(sink, depth + 1, opts.indent);
    }
    auto kres = write_string_value(sink, k, opts, depth + 1, false);
    if (!kres) {
      return kres;
    }
    sink.append(": ", 2);
    auto vres = write_string_value(sink, v, opts, depth + 1, false);
    if (!vres) {
      return vres;
    }
    ++count;
  }
  if (truncated) {
    if constexpr (std::ranges::sized_range<U>) {
      write_truncation_marker(sink, count, std::ranges::size(val), true, opts,
                              depth);
    }
    else {
      write_truncation_marker(sink, count, 0, false, opts, depth);
    }
  }
  if ((count > 0 || truncated) && opts.pretty) {
    write_indent(sink, depth, opts.indent);
  }
  sink.push_back('}');
  return {};
}

template <typename T>
[[nodiscard]] expected<void, error> write_string_value(
    codec::string_sink& sink, const T& val, const write_options& opts,
    uint32_t depth, bool is_root) {
  if (depth > opts.max_depth) [[unlikely]] {
    sink.append("<max_depth>", 11);
    return {};
  }

  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_writer<U, format, codec::string_sink,
                                         write_options>) {
    return codec::invoke_custom_writer<format>(val, sink, opts);
  }
  else if constexpr (std::same_as<U, std::nullptr_t>) {
    sink.append("nullptr", 7);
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
    write_char_literal(sink, val);
    return {};
  }
  else if constexpr (std::same_as<U, std::byte>) {
    sink.append("0x", 2);
    write_hex_byte(sink, std::to_integer<unsigned char>(val));
    return {};
  }
  else if constexpr (char_type<U>) {
    using unsigned_t = std::make_unsigned_t<U>;
    write_int(sink, static_cast<unsigned_t>(val));
    return {};
  }
  else if constexpr (integral_type<U>) {
    write_int(sink, val);
    return {};
  }
  else if constexpr (floating_type<U>) {
    write_float(sink, val);
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (opts.write_enum_as_string) {
      if (auto name = refl::enum_to_name(val)) {
        sink.append(*name);
        return {};
      }
    }
    sink.append(refl::short_type_name<U>());
    sink.push_back('(');
    write_int(sink, static_cast<std::underlying_type_t<U>>(val));
    sink.push_back(')');
    return {};
  }
  else if constexpr (contiguous_byte_range<U>) {
    write_binary_preview(sink, std::ranges::data(val), std::ranges::size(val),
                         opts.max_binary_bytes);
    return {};
  }
  else if constexpr (c_array_type<U> &&
                     std::same_as<std::remove_extent_t<U>, char>) {
    write_text_string(sink, trim_fixed_z(val, std::extent_v<U>), opts);
    return {};
  }
  else if constexpr (c_array_type<U> &&
                     std::same_as<std::remove_extent_t<U>, char8_t>) {
    write_text_string(
        sink,
        trim_fixed_z(reinterpret_cast<const char*>(val), std::extent_v<U>),
        opts);
    return {};
  }
  else if constexpr (string_like<U>) {
    write_text_string(sink, std::string_view{val}, opts);
    return {};
  }
  else if constexpr (std::same_as<U, std::u8string> ||
                     std::same_as<U, std::u8string_view>) {
    write_text_string(
        sink,
        std::string_view(reinterpret_cast<const char*>(val.data()), val.size()),
        opts);
    return {};
  }
  else if constexpr (std::same_as<U, const char*> || std::same_as<U, char*>) {
    if (!val) {
      sink.append("nullptr", 7);
    }
    else {
      write_text_string(sink, std::string_view(val), opts);
    }
    return {};
  }
  else if constexpr (std::same_as<U, const char8_t*> ||
                     std::same_as<U, char8_t*>) {
    if (!val) {
      sink.append("nullptr", 7);
    }
    else {
      write_text_string(
          sink, std::string_view(reinterpret_cast<const char*>(val)), opts);
    }
    return {};
  }
  else if constexpr (optional_type<U>) {
    if (!val.has_value()) {
      sink.append("null", 4);
      return {};
    }
    return write_string_value(sink, *val, opts, depth, false);
  }
  else if constexpr (smart_ptr_type<U>) {
    if (!val) {
      sink.append("null", 4);
      return {};
    }
    return write_string_value(sink, *val, opts, depth, false);
  }
  else if constexpr (variant_type<U>) {
    if (val.valueless_by_exception()) [[unlikely]] {
      sink.append("<valueless>", 11);
      return {};
    }
    return std::visit(
        [&](const auto& alt) -> expected<void, error> {
          return write_string_value(sink, alt, opts, depth, false);
        },
        val);
  }
  else if constexpr (pair_type<U>) {
    sink.push_back('(');
    auto r1 = write_string_value(sink, val.first, opts, depth + 1, false);
    if (!r1) {
      return r1;
    }
    sink.append(", ", 2);
    auto r2 = write_string_value(sink, val.second, opts, depth + 1, false);
    if (!r2) {
      return r2;
    }
    sink.push_back(')');
    return {};
  }
  else if constexpr (tuple_type<U>) {
    sink.push_back('(');
    expected<void, error> status{};
    std::apply(
        [&](const auto&... elems) {
          size_t idx = 0;
          auto write_one = [&](const auto& elem) -> bool {
            if (idx++ > 0) {
              sink.append(", ", 2);
            }
            auto r = write_string_value(sink, elem, opts, depth + 1, false);
            if (!r) {
              status = std::move(r);
              return false;
            }
            return true;
          };
          (write_one(elems) && ...);
        },
        val);
    if (!status) {
      return status;
    }
    sink.push_back(')');
    return {};
  }
  else if constexpr (map_container<U>) {
    return write_map_like(sink, val, opts, depth);
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U>) {
    return write_sequence_like(sink, val, opts, depth);
  }
  else if constexpr (refl::reflectable<U>) {
    sink.append(refl::meta<U>::struct_name());
    if ((is_root && opts.show_size) || (!is_root && opts.show_nested_size)) {
      sink.append("[size=", 6);
      write_int(sink, sizeof(U));
      sink.push_back(']');
    }
    sink.push_back('(');
    constexpr size_t N = refl::meta<U>::count;
    if constexpr (N == 0) {
      sink.push_back(')');
      return {};
    }
    else {
      auto res = refl::for_each_field(
          val, [&](const auto& field, auto info) -> expected<void, error> {
            if constexpr (decltype(info)::index > 0) {
              sink.push_back(',');
              if (!opts.pretty) {
                sink.push_back(' ');
              }
            }
            if (opts.pretty) {
              write_indent(sink, depth + 1, opts.indent);
            }
            sink.append(info.name);
            sink.push_back('=');
            using FieldT = std::remove_cvref_t<decltype(field)>;
            if constexpr (decltype(info)::template has_attr<iguana::binary_t> &&
                          string_like<FieldT>) {
              write_binary_preview(sink, field.data(), field.size(),
                                   opts.max_binary_bytes);
              return {};
            }
            else {
              return write_string_value(sink, field, opts, depth + 1, false);
            }
          });
      if (!res) {
        return res;
      }
      if (opts.pretty) {
        write_indent(sink, depth, opts.indent);
      }
      sink.push_back(')');
      return {};
    }
  }
  else if constexpr (std::is_pointer_v<U> &&
                     std::is_function_v<std::remove_pointer_t<U>>) {
    if (!val) {
      sink.append("nullptr", 7);
    }
    else {
      sink.push_back('<');
      sink.append(refl::short_type_name<U>());
      sink.push_back('>');
    }
    return {};
  }
  else if constexpr (std::is_pointer_v<U>) {
    write_ptr_hex(sink, static_cast<const volatile void*>(val));
    return {};
  }
  else {
    sink.push_back('<');
    sink.append(refl::short_type_name<U>());
    sink.push_back('>');
    return {};
  }
}

}  // namespace iguana::string::detail
