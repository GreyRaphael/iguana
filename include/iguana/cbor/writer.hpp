#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "iguana/cbor/options.hpp"
#include "iguana/cbor/wire.hpp"
#include "iguana/codec/codec.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/attrs.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "refl/attrs.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"

namespace iguana::cbor::detail {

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

template <typename Buffer>
inline void write_cbor_bytes(codec::byte_sink<Buffer>& sink, uint8_t major,
                             const void* data, size_t len) {
  write_head(sink, major, static_cast<uint64_t>(len));
  sink.append_bytes(data, len);
}

template <typename Buffer>
inline void write_cbor_text(codec::byte_sink<Buffer>& sink,
                            std::string_view sv) {
  write_cbor_bytes(sink, 3u, sv.data(), sv.size());
}

template <typename T, size_t I>
consteval auto make_compact_cbor_key() noexcept {
  constexpr std::string_view name = refl::meta<T>::names[I];
  constexpr size_t len = name.size();
  constexpr size_t hdr_len = (len <= 23u) ? 1u : (len <= 0xFFu) ? 2u : 3u;
  std::array<uint8_t, hdr_len + len> arr{};
  constexpr uint8_t major_bits = static_cast<uint8_t>(3u << 5);
  if constexpr (len <= 23u) {
    arr[0] = static_cast<uint8_t>(major_bits | len);
  }
  else if constexpr (len <= 0xFFu) {
    arr[0] = static_cast<uint8_t>(major_bits | 24u);
    arr[1] = static_cast<uint8_t>(len);
  }
  else {
    arr[0] = static_cast<uint8_t>(major_bits | 25u);
    arr[1] = static_cast<uint8_t>((len >> 8u) & 0xFFu);
    arr[2] = static_cast<uint8_t>(len & 0xFFu);
  }
  for (size_t k = 0; k < len; ++k) {
    arr[hdr_len + k] = static_cast<uint8_t>(name[k]);
  }
  return arr;
}

template <typename T, size_t I>
inline constexpr auto compact_cbor_key = make_compact_cbor_key<T, I>();

template <typename T>
consteval auto make_deterministic_field_order() noexcept {
  constexpr size_t N = refl::meta<T>::count;
  std::array<size_t, (N > 0 ? N : 1)> order{};
  for (size_t i = 0; i < N; ++i) {
    order[i] = i;
  }
  auto less_cbor_text = [](std::string_view a,
                           std::string_view b) constexpr noexcept {
    if (a.size() != b.size()) {
      return a.size() < b.size();
    }
    for (size_t k = 0; k < a.size(); ++k) {
      const auto ua = static_cast<unsigned char>(a[k]);
      const auto ub = static_cast<unsigned char>(b[k]);
      if (ua != ub) {
        return ua < ub;
      }
    }
    return false;
  };
  for (size_t i = 1; i < N; ++i) {
    const size_t key_idx = order[i];
    size_t j = i;
    while (j > 0 && less_cbor_text(refl::meta<T>::names[key_idx],
                                   refl::meta<T>::names[order[j - 1]])) {
      order[j] = order[j - 1];
      --j;
    }
    order[j] = key_idx;
  }
  return order;
}

template <typename T>
inline constexpr auto deterministic_field_order =
    make_deterministic_field_order<T>();

template <bool AsBinary = false, typename T = int, typename Buffer = std::string>
[[nodiscard]] expected<void, error> write_cbor_value(
    codec::byte_sink<Buffer>& sink, const T& val, const write_options& opts);

template <size_t I, typename TupleT, typename Buffer>
[[nodiscard]] inline expected<void, error> write_cbor_tuple_elems(
    codec::byte_sink<Buffer>& sink, const TupleT& tup,
    const write_options& opts) {
  if constexpr (I < std::tuple_size_v<TupleT>) {
    if (auto r = write_cbor_value<false>(sink, std::get<I>(tup), opts); !r) {
      return r;
    }
    return write_cbor_tuple_elems<I + 1>(sink, tup, opts);
  }
  else {
    return {};
  }
}

template <bool AsBinary, typename T, typename Buffer>
[[nodiscard]] expected<void, error> write_cbor_value(
    codec::byte_sink<Buffer>& sink, const T& val, const write_options& opts) {
  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_writer<U, format, codec::byte_sink<Buffer>,
                                         write_options>) {
    return codec::invoke_custom_writer<format>(val, sink, opts);
  }
  else if constexpr (std::same_as<U, std::nullptr_t>) {
    write_null(sink);
    return {};
  }
  else if constexpr (bool_type<U>) {
    write_bool(sink, val);
    return {};
  }
  else if constexpr (std::same_as<U, char>) {
    write_cbor_text(sink, std::string_view(&val, 1));
    return {};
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
  else if constexpr (floating_type<U>) {
    if (opts.deterministic) {
      write_float_deterministic(sink, static_cast<double>(val));
    }
    else if constexpr (std::same_as<U, float>) {
      write_float32(sink, val);
    }
    else {
      write_float64(sink, static_cast<double>(val));
    }
    return {};
  }
  else if constexpr (binary_bytes_type<U>) {
    write_cbor_bytes(sink, 2u, std::data(val), std::size(val));
    return {};
  }
  else if constexpr (enum_type<U>) {
    if (opts.write_enum_as_string) {
      if (auto name = refl::enum_to_name(val)) {
        write_cbor_text(sink, *name);
        return {};
      }
    }
    return write_cbor_value<false>(
        sink, static_cast<std::underlying_type_t<U>>(val), opts);
  }
  else if constexpr (string_like<U>) {
    const std::string_view sv(val);
    if constexpr (AsBinary) {
      write_cbor_bytes(sink, 2u, sv.data(), sv.size());
    }
    else {
      write_cbor_text(sink, sv);
    }
    return {};
  }
  else if constexpr (optional_type<U>) {
    if (!val.has_value()) {
      write_null(sink);
      return {};
    }
    return write_cbor_value<AsBinary>(sink, *val, opts);
  }
  else if constexpr (smart_ptr_type<U>) {
    if (!val) {
      write_null(sink);
      return {};
    }
    return write_cbor_value<AsBinary>(sink, *val, opts);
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
            write_null(sink);
            return {};
          }
          else {
            return write_cbor_value<AsBinary>(sink, alt, opts);
          }
        },
        val);
  }
  else if constexpr (sequence_container<U> || set_container<U> ||
                     fixed_array_type<U>) {
    const size_t len = static_cast<size_t>(std::ranges::distance(val));
    write_head(sink, 4u, static_cast<uint64_t>(len));
    for (auto&& elem : val) {
      if constexpr (std::same_as<U, std::vector<bool>>) {
        const bool b = elem;
        if (auto r = write_cbor_value<AsBinary>(sink, b, opts); !r) {
          return r;
        }
      }
      else {
        if (auto r = write_cbor_value<AsBinary>(sink, elem, opts); !r) {
          return r;
        }
      }
    }
    return {};
  }
  else if constexpr (map_container<U>) {
    if (opts.deterministic) {
      using mapped_t = typename U::mapped_type;
      struct encoded_entry {
        std::string key_bytes;
        const mapped_t* val_ptr;
      };
      std::vector<encoded_entry> entries;
      entries.reserve(val.size());
      for (const auto& [k, v] : val) {
        std::string kbuf;
        codec::byte_sink<std::string> ksink(kbuf);
        if (auto kr = write_cbor_value<false>(ksink, k, opts); !kr) {
          return kr;
        }
        ksink.flush();
        entries.push_back(encoded_entry{std::move(kbuf), std::addressof(v)});
      }
      std::sort(entries.begin(), entries.end(),
                [](const encoded_entry& a, const encoded_entry& b) noexcept {
                  const size_t n =
                      std::min(a.key_bytes.size(), b.key_bytes.size());
                  if (n > 0) {
                    const int cmp = std::memcmp(a.key_bytes.data(),
                                                b.key_bytes.data(), n);
                    if (cmp != 0) {
                      return cmp < 0;
                    }
                  }
                  return a.key_bytes.size() < b.key_bytes.size();
                });
      write_head(sink, 5u, static_cast<uint64_t>(entries.size()));
      for (const auto& e : entries) {
        sink.append_bytes(e.key_bytes.data(), e.key_bytes.size());
        if (auto vr = write_cbor_value<AsBinary>(sink, *e.val_ptr, opts);
            !vr) {
          return vr;
        }
      }
      return {};
    }
    write_head(sink, 5u, static_cast<uint64_t>(val.size()));
    for (const auto& [k, v] : val) {
      if (auto kr = write_cbor_value<false>(sink, k, opts); !kr) return kr;
      if (auto vr = write_cbor_value<AsBinary>(sink, v, opts); !vr) return vr;
    }
    return {};
  }
  else if constexpr (pair_type<U>) {
    write_head(sink, 4u, 2u);
    if (auto r1 = write_cbor_value<false>(sink, val.first, opts); !r1) {
      return r1;
    }
    return write_cbor_value<false>(sink, val.second, opts);
  }
  else if constexpr (tuple_type<U>) {
    constexpr size_t N = std::tuple_size_v<U>;
    write_head(sink, 4u, static_cast<uint64_t>(N));
    return write_cbor_tuple_elems<0>(sink, val, opts);
  }
  else if constexpr (refl::reflectable<U>) {
    constexpr size_t N = refl::meta<U>::count;
    if (opts.struct_as_array) {
      write_head(sink, 4u, static_cast<uint64_t>(N));
      return refl::for_each_field(
          val, [&](const auto& field, auto info) -> expected<void, error> {
            constexpr bool is_bin =
                decltype(info)::template has_attr<iguana::binary_t>;
            return write_cbor_value<is_bin>(sink, field, opts);
          });
    }
    else {
      write_head(sink, 5u, static_cast<uint64_t>(N));
      if (opts.deterministic) {
        expected<void, error> status{};
        [&]<size_t... Pos>(std::index_sequence<Pos...>) {
          auto step = [&](auto pos_c) -> bool {
            constexpr size_t I =
                deterministic_field_order<U>[decltype(pos_c)::value];
            constexpr bool is_bin =
                refl::meta<U>::template field_info<I>::template has_attr<
                    iguana::binary_t>;
            if constexpr (refl::meta<U>::names[I].size() <= 65535u) {
              constexpr auto& key = compact_cbor_key<U, I>;
              sink.append_bytes(key.data(), key.size());
            }
            else {
              write_cbor_text(sink, refl::meta<U>::names[I]);
            }
            auto r = write_cbor_value<is_bin>(
                sink, refl::meta<U>::template get<I>(val), opts);
            if (!r) {
              status = std::move(r);
              return false;
            }
            return true;
          };
          (step(std::integral_constant<size_t, Pos>{}) && ...);
        }(std::make_index_sequence<N>{});
        return status;
      }
      return refl::for_each_field(
          val, [&](const auto& field, auto info) -> expected<void, error> {
            constexpr size_t I = decltype(info)::index;
            constexpr bool is_bin =
                decltype(info)::template has_attr<iguana::binary_t>;
            if constexpr (refl::meta<U>::names[I].size() <= 65535u) {
              constexpr auto& key = compact_cbor_key<U, I>;
              sink.append_bytes(key.data(), key.size());
            }
            else {
              write_cbor_text(sink, info.name);
            }
            return write_cbor_value<is_bin>(sink, field, opts);
          });
    }
  }
  else {
    static_assert(sizeof(U) == 0, "type is not serializable to CBOR");
    return make_error(errc::unsupported_type, 0,
                      "type is not serializable to CBOR");
  }
}

}  // namespace iguana::cbor::detail
