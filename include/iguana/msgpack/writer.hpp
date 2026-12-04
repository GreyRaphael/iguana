#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "iguana/codec/codec.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/attrs.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/msgpack/options.hpp"
#include "iguana/msgpack/wire.hpp"
#include "refl/attrs.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"

namespace iguana::msgpack::detail {

template <typename T>
struct is_byte_array : std::false_type {};

template <size_t N>
struct is_byte_array<std::array<std::byte, N>> : std::true_type {};

template <typename T>
concept binary_bytes_type =
    (sequence_container<T> &&
     std::same_as<typename std::remove_cvref_t<T>::value_type, std::byte>) ||
    (span_type<T> &&
     std::same_as<std::remove_cv_t<typename std::remove_cvref_t<T>::value_type>,
                  std::byte>) ||
    is_byte_array<std::remove_cvref_t<T>>::value ||
    (c_array_type<T> &&
     std::same_as<std::remove_extent_t<std::remove_cvref_t<T>>, std::byte>);

template <typename T, typename Buffer>
[[nodiscard]] expected<void, error> write_msgpack_str(
    codec::byte_sink<Buffer>& sink, std::string_view sv) {
  auto h = write_str_header(sink, sv.size());
  if (!h) return h;
  sink.append_bytes(sv);
  return {};
}

template <typename Buffer>
[[nodiscard]] expected<void, error> write_msgpack_bin(
    codec::byte_sink<Buffer>& sink, const void* data, size_t len) {
  auto h = write_bin_header(sink, len);
  if (!h) return h;
  sink.append_bytes(data, len);
  return {};
}

template <typename T, size_t I>
consteval auto make_compact_msgpack_key() noexcept {
  constexpr std::string_view name = refl::meta<T>::names[I];
  constexpr size_t len = name.size();
  constexpr size_t hdr_len = (len <= 31u) ? 1u : (len <= 0xFFu) ? 2u : 3u;
  std::array<uint8_t, hdr_len + len> arr{};
  if constexpr (len <= 31u) {
    arr[0] = static_cast<uint8_t>(0xA0u | len);
  }
  else if constexpr (len <= 0xFFu) {
    arr[0] = 0xD9u;
    arr[1] = static_cast<uint8_t>(len);
  }
  else {
    arr[0] = 0xDAu;
    arr[1] = static_cast<uint8_t>((len >> 8u) & 0xFFu);
    arr[2] = static_cast<uint8_t>(len & 0xFFu);
  }
  for (size_t k = 0; k < len; ++k) {
    arr[hdr_len + k] = static_cast<uint8_t>(name[k]);
  }
  return arr;
}

template <typename T, size_t I>
inline constexpr auto compact_msgpack_key = make_compact_msgpack_key<T, I>();

template <bool AsBinary = false, typename T = int, typename Buffer = std::string>
[[nodiscard]] expected<void, error> write_msgpack_value(
    codec::byte_sink<Buffer>& sink, const T& val, const write_options& opts);

template <bool AsBinary, typename T, typename Buffer>
[[nodiscard]] expected<void, error> write_msgpack_value(
    codec::byte_sink<Buffer>& sink, const T& val, const write_options& opts) {
  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_writer<U, format, codec::byte_sink<Buffer>,
                                         write_options>) {
    return codec::invoke_custom_writer<format>(val, sink, opts);
  }
  else if constexpr (std::same_as<U, std::nullptr_t>) {
    write_nil(sink);
    return {};
  }
  else if constexpr (bool_type<U>) {
    write_bool(sink, val);
    return {};
  }
  else if constexpr (std::same_as<U, char>) {
    return write_msgpack_str<U>(sink, std::string_view(&val, 1));
  }
  else if constexpr (integral_type<U>) {
    if constexpr (std::is_signed_v<U>) {
      write_int(sink, static_cast<int64_t>(val));
    }
    else {
      write_uint(sink, static_cast<uint64_t>(val));
    }
    return {};
  }
  else if constexpr (std::same_as<U, float>) {
    write_float32(sink, val);
    return {};
  }
  else if constexpr (floating_type<U>) {
    write_float64(sink, static_cast<double>(val));
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (opts.write_enum_as_string) {
      if (auto name = refl::enum_to_name(val)) {
        return write_msgpack_str<U>(sink, *name);
      }
    }
    return write_msgpack_value<false>(
        sink, static_cast<std::underlying_type_t<U>>(val), opts);
  }
  else if constexpr (binary_bytes_type<U>) {
    return write_msgpack_bin(sink, std::data(val), std::size(val));
  }
  else if constexpr (string_like<U>) {
    const std::string_view sv(val);
    if constexpr (AsBinary) {
      return write_msgpack_bin(sink, sv.data(), sv.size());
    }
    else {
      return write_msgpack_str<U>(sink, sv);
    }
  }
  else if constexpr (optional_type<U>) {
    if (!val.has_value()) {
      write_nil(sink);
      return {};
    }
    return write_msgpack_value<AsBinary>(sink, *val, opts);
  }
  else if constexpr (smart_ptr_type<U>) {
    if (!val) {
      write_nil(sink);
      return {};
    }
    return write_msgpack_value<AsBinary>(sink, *val, opts);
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
            write_nil(sink);
            return {};
          }
          else {
            return write_msgpack_value<AsBinary>(sink, alt, opts);
          }
        },
        val);
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U>) {
    const size_t len = static_cast<size_t>(std::ranges::distance(val));
    if (auto h = write_array_header(sink, len); !h) return h;
    for (auto&& elem : val) {
      if constexpr (std::same_as<U, std::vector<bool>>) {
        const bool b = elem;
        if (auto r = write_msgpack_value<AsBinary>(sink, b, opts); !r) {
          return r;
        }
      }
      else {
        if (auto r = write_msgpack_value<AsBinary>(sink, elem, opts); !r) {
          return r;
        }
      }
    }
    return {};
  }
  else if constexpr (map_container<U>) {
    if (auto h = write_map_header(sink, val.size()); !h) return h;
    for (const auto& [k, v] : val) {
      if (auto kr = write_msgpack_value<false>(sink, k, opts); !kr) return kr;
      if (auto vr = write_msgpack_value<AsBinary>(sink, v, opts); !vr) {
        return vr;
      }
    }
    return {};
  }
  else if constexpr (pair_type<U>) {
    if (auto h = write_array_header(sink, 2); !h) return h;
    if (auto r1 = write_msgpack_value<false>(sink, val.first, opts); !r1) {
      return r1;
    }
    return write_msgpack_value<false>(sink, val.second, opts);
  }
  else if constexpr (tuple_type<U>) {
    constexpr size_t N = std::tuple_size_v<U>;
    if (auto h = write_array_header(sink, N); !h) return h;
    expected<void, error> status{};
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto step = [&](auto idx_c) -> bool {
        constexpr size_t I = decltype(idx_c)::value;
        auto r = write_msgpack_value<false>(sink, std::get<I>(val), opts);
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
  else if constexpr (refl::reflectable<U>) {
    constexpr size_t N = refl::meta<U>::count;
    if (opts.struct_as_array) {
      if (auto h = write_array_header(sink, N); !h) return h;
      return refl::for_each_field(
          val, [&](const auto& field, auto info) -> expected<void, error> {
            constexpr bool is_bin =
                decltype(info)::template has_attr<iguana::binary_t>;
            return write_msgpack_value<is_bin>(sink, field, opts);
          });
    }
    else {
      if (auto h = write_map_header(sink, N); !h) return h;
      return refl::for_each_field(
          val, [&](const auto& field, auto info) -> expected<void, error> {
            constexpr size_t I = decltype(info)::index;
            constexpr bool is_bin =
                decltype(info)::template has_attr<iguana::binary_t>;
            if constexpr (refl::meta<U>::names[I].size() <= 65535u) {
              constexpr auto& key = compact_msgpack_key<U, I>;
              sink.append_bytes(key.data(), key.size());
            }
            else {
              if (auto kr = write_msgpack_str<U>(sink, info.name); !kr) {
                return kr;
              }
            }
            return write_msgpack_value<is_bin>(sink, field, opts);
          });
    }
  }
  else {
    static_assert(sizeof(U) == 0, "type is not serializable to MessagePack");
    return make_error(errc::unsupported_type, 0,
                      "type is not serializable to MessagePack");
  }
}

}  // namespace iguana::msgpack::detail
