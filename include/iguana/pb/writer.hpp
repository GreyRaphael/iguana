#pragma once

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "iguana/codec/codec.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/pb/schema.hpp"
#include "iguana/pb/wire.hpp"
#include "iguana/reflect/meta.hpp"

namespace iguana::pb::detail {

template <typename T>
[[nodiscard]] constexpr bool is_pb_zero(const T& v) noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (is_pb_wrapper_v<U>) {
    return v.value == 0;
  }
  else if constexpr (bool_type<U>) {
    return !v;
  }
  else if constexpr (integral_type<U>) {
    return v == 0;
  }
  else if constexpr (floating_type<U>) {
    return std::bit_cast<std::conditional_t<sizeof(U) == 4, uint32_t, uint64_t>>(
               v) == 0;
  }
  else if constexpr (enum_type<U>) {
    return static_cast<std::underlying_type_t<U>>(v) == 0;
  }
  else {
    return false;
  }
}

template <encoding_mode Mode, typename T>
[[nodiscard]] constexpr size_t scalar_byte_size(const T& v) noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (std::same_as<U, sint32>) {
    return varint_size(encode_zigzag32(v.value));
  }
  else if constexpr (std::same_as<U, sint64>) {
    return varint_size(encode_zigzag64(v.value));
  }
  else if constexpr (std::same_as<U, fixed32> || std::same_as<U, sfixed32> ||
                     std::same_as<U, float>) {
    return 4;
  }
  else if constexpr (std::same_as<U, fixed64> || std::same_as<U, sfixed64> ||
                     std::same_as<U, double>) {
    return 8;
  }
  else if constexpr (Mode == encoding_mode::zigzag) {
    if constexpr (sizeof(U) <= 4) {
      return varint_size(encode_zigzag32(static_cast<int32_t>(v)));
    }
    else {
      return varint_size(encode_zigzag64(static_cast<int64_t>(v)));
    }
  }
  else if constexpr (Mode == encoding_mode::fixed) {
    return sizeof(U);
  }
  else if constexpr (bool_type<U>) {
    return 1;
  }
  else if constexpr (integral_type<U>) {
    return varint_size(to_varint_u64(v));
  }
  else if constexpr (enum_type<U>) {
    return varint_size(to_varint_u64(static_cast<std::underlying_type_t<U>>(v)));
  }
  else {
    return 0;
  }
}

template <encoding_mode Mode, typename T, typename Buffer>
inline void write_scalar_payload(const T& v, codec::byte_sink<Buffer>& sink) {
  using U = std::remove_cvref_t<T>;
  if constexpr (std::same_as<U, sint32>) {
    encode_varint(encode_zigzag32(v.value), sink);
  }
  else if constexpr (std::same_as<U, sint64>) {
    encode_varint(encode_zigzag64(v.value), sink);
  }
  else if constexpr (std::same_as<U, fixed32> || std::same_as<U, sfixed32> ||
                     std::same_as<U, fixed64> || std::same_as<U, sfixed64>) {
    sink.write_le(v.value);
  }
  else if constexpr (std::same_as<U, float> || std::same_as<U, double>) {
    sink.write_le(v);
  }
  else if constexpr (Mode == encoding_mode::zigzag) {
    if constexpr (sizeof(U) <= 4) {
      encode_varint(encode_zigzag32(static_cast<int32_t>(v)), sink);
    }
    else {
      encode_varint(encode_zigzag64(static_cast<int64_t>(v)), sink);
    }
  }
  else if constexpr (Mode == encoding_mode::fixed) {
    sink.write_le(v);
  }
  else if constexpr (bool_type<U>) {
    sink.push_byte(v ? 1u : 0u);
  }
  else if constexpr (integral_type<U>) {
    encode_varint(to_varint_u64(v), sink);
  }
  else if constexpr (enum_type<U>) {
    encode_varint(to_varint_u64(static_cast<std::underlying_type_t<U>>(v)),
                  sink);
  }
}

template <typename T>
size_t measure_pb_message(const T& msg, std::vector<uint32_t>& sizes);

template <typename T, typename Buffer>
void write_pb_message(const T& msg, const std::vector<uint32_t>& sizes,
                      size_t& size_idx, codec::byte_sink<Buffer>& sink);

template <encoding_mode Mode, bool OmitDefault, typename T>
size_t measure_pb_field(uint32_t field_no, const T& val,
                        std::vector<uint32_t>& sizes) {
  using U = std::remove_cvref_t<T>;
  constexpr wire_type wt = scalar_wire_type<U, Mode>();
  const size_t tag_sz = varint_size(make_tag(field_no, wt));

  if constexpr (is_packed_eligible<U>()) {
    if constexpr (OmitDefault) {
      if (is_pb_zero(val)) {
        return 0;
      }
    }
    return tag_sz + scalar_byte_size<Mode>(val);
  }
  else if constexpr (string_like<U>) {
    const std::string_view sv(val);
    if constexpr (OmitDefault) {
      if (sv.empty()) {
        return 0;
      }
    }
    return tag_sz + varint_size(sv.size()) + sv.size();
  }
  else if constexpr (optional_type<U> || smart_ptr_type<U>) {
    if (!val) {
      return 0;
    }
    return measure_pb_field<Mode, false>(field_no, *val, sizes);
  }
  else if constexpr (sequence_container<U>) {
    using elem_t = typename U::value_type;
    if constexpr (is_packed_eligible<elem_t>()) {
      if (val.empty()) {
        return 0;
      }
      const size_t slot = sizes.size();
      sizes.push_back(0);
      size_t payload_sz = 0;
      for (const auto& elem : val) {
        payload_sz += scalar_byte_size<Mode>(elem);
      }
      sizes[slot] = static_cast<uint32_t>(payload_sz);
      return tag_sz + varint_size(payload_sz) + payload_sz;
    }
    else {
      size_t total = 0;
      for (const auto& elem : val) {
        total += measure_pb_field<Mode, false>(field_no, elem, sizes);
      }
      return total;
    }
  }
  else if constexpr (map_container<U>) {
    size_t total = 0;
    for (const auto& [k, v] : val) {
      const size_t slot = sizes.size();
      sizes.push_back(0);
      const size_t entry_sz =
          measure_pb_field<encoding_mode::normal, false>(1, k, sizes) +
          measure_pb_field<Mode, false>(2, v, sizes);
      sizes[slot] = static_cast<uint32_t>(entry_sz);
      total += tag_sz + varint_size(entry_sz) + entry_sz;
    }
    return total;
  }
  else if constexpr (refl::reflectable<U>) {
    const size_t slot = sizes.size();
    sizes.push_back(0);
    const size_t sub_sz = measure_pb_message(val, sizes);
    if (sub_sz == 0) {
      sizes.resize(slot + 1);
      sizes[slot] = 0;
      if constexpr (OmitDefault) {
        return 0;
      }
      else {
        return tag_sz + 1;  // tag + varint(0)
      }
    }
    sizes[slot] = static_cast<uint32_t>(sub_sz);
    return tag_sz + varint_size(sub_sz) + sub_sz;
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported type in pb::writer");
    return 0;
  }
}

template <encoding_mode Mode, bool OmitDefault, typename T, typename Buffer>
void write_pb_field(uint32_t field_no, const T& val,
                    const std::vector<uint32_t>& sizes, size_t& size_idx,
                    codec::byte_sink<Buffer>& sink) {
  using U = std::remove_cvref_t<T>;
  constexpr wire_type wt = scalar_wire_type<U, Mode>();

  if constexpr (is_packed_eligible<U>()) {
    if constexpr (OmitDefault) {
      if (is_pb_zero(val)) {
        return;
      }
    }
    encode_varint(make_tag(field_no, wt), sink);
    write_scalar_payload<Mode>(val, sink);
  }
  else if constexpr (string_like<U>) {
    const std::string_view sv(val);
    if constexpr (OmitDefault) {
      if (sv.empty()) {
        return;
      }
    }
    encode_varint(make_tag(field_no, wire_type::length_delimited), sink);
    encode_varint(sv.size(), sink);
    sink.append_bytes(sv);
  }
  else if constexpr (optional_type<U> || smart_ptr_type<U>) {
    if (!val) {
      return;
    }
    write_pb_field<Mode, false>(field_no, *val, sizes, size_idx, sink);
  }
  else if constexpr (sequence_container<U>) {
    using elem_t = typename U::value_type;
    if constexpr (is_packed_eligible<elem_t>()) {
      if (val.empty()) {
        return;
      }
      const uint32_t payload_sz = sizes[size_idx++];
      encode_varint(make_tag(field_no, wire_type::length_delimited), sink);
      encode_varint(payload_sz, sink);
      for (const auto& elem : val) {
        write_scalar_payload<Mode>(elem, sink);
      }
    }
    else {
      for (const auto& elem : val) {
        write_pb_field<Mode, false>(field_no, elem, sizes, size_idx, sink);
      }
    }
  }
  else if constexpr (map_container<U>) {
    for (const auto& [k, v] : val) {
      const uint32_t entry_sz = sizes[size_idx++];
      encode_varint(make_tag(field_no, wire_type::length_delimited), sink);
      encode_varint(entry_sz, sink);
      write_pb_field<encoding_mode::normal, false>(1, k, sizes, size_idx, sink);
      write_pb_field<Mode, false>(2, v, sizes, size_idx, sink);
    }
  }
  else if constexpr (refl::reflectable<U>) {
    const uint32_t sub_sz = sizes[size_idx++];
    if (sub_sz == 0) {
      if constexpr (!OmitDefault) {
        encode_varint(make_tag(field_no, wire_type::length_delimited), sink);
        sink.push_byte(0);
      }
      return;
    }
    encode_varint(make_tag(field_no, wire_type::length_delimited), sink);
    encode_varint(sub_sz, sink);
    write_pb_message(val, sizes, size_idx, sink);
  }
}

template <typename Meta, size_t FieldIdx, typename VariantT>
consteval auto make_oneof_fn_table() noexcept {
  return []<size_t... As>(std::index_sequence<As...>) {
    return std::array<uint32_t, sizeof...(As)>{
        Meta::field_number_for(FieldIdx, As)...};
  }(std::make_index_sequence<std::variant_size_v<VariantT>>{});
}

template <typename T>
size_t measure_pb_message(const T& msg, std::vector<uint32_t>& sizes) {
  using U = std::remove_cvref_t<T>;
  using Meta = pb_meta<U>;
  size_t total = 0;

  refl::for_each_field(msg, [&](const auto& field, auto info) {
    constexpr size_t I = decltype(info)::index;
    using FT = std::remove_cvref_t<decltype(field)>;
    if constexpr (!decltype(info)::template has_attr<unknown_fields_t>) {
      constexpr encoding_mode mode = Meta::template mode_for<I>();
      if constexpr (variant_type<FT>) {
        const size_t active = field.index();
        constexpr auto fn_table = make_oneof_fn_table<Meta, I, FT>();
        std::visit(
            [&](const auto& alt) {
              using AltT = std::remove_cvref_t<decltype(alt)>;
              if constexpr (!std::same_as<AltT, std::monostate>) {
                total +=
                    measure_pb_field<mode, false>(fn_table[active], alt, sizes);
              }
            },
            field);
      }
      else {
        constexpr uint32_t fn = Meta::field_number_for(I, 0);
        total += measure_pb_field<mode, true>(fn, field, sizes);
      }
    }
  });

  if constexpr (Meta::has_unknown_fields) {
    total += refl::meta<U>::template get<*Meta::unknown_fields_index>(msg).size();
  }
  return total;
}

template <typename T, typename Buffer>
void write_pb_message(const T& msg, const std::vector<uint32_t>& sizes,
                      size_t& size_idx, codec::byte_sink<Buffer>& sink) {
  using U = std::remove_cvref_t<T>;
  using Meta = pb_meta<U>;

  refl::for_each_field(msg, [&](const auto& field, auto info) {
    constexpr size_t I = decltype(info)::index;
    using FT = std::remove_cvref_t<decltype(field)>;
    if constexpr (!decltype(info)::template has_attr<unknown_fields_t>) {
      constexpr encoding_mode mode = Meta::template mode_for<I>();
      if constexpr (variant_type<FT>) {
        const size_t active = field.index();
        constexpr auto fn_table = make_oneof_fn_table<Meta, I, FT>();
        std::visit(
            [&](const auto& alt) {
              using AltT = std::remove_cvref_t<decltype(alt)>;
              if constexpr (!std::same_as<AltT, std::monostate>) {
                write_pb_field<mode, false>(fn_table[active], alt, sizes,
                                            size_idx, sink);
              }
            },
            field);
      }
      else {
        constexpr uint32_t fn = Meta::field_number_for(I, 0);
        write_pb_field<mode, true>(fn, field, sizes, size_idx, sink);
      }
    }
  });

  if constexpr (Meta::has_unknown_fields) {
    sink.append_bytes(
        refl::meta<U>::template get<*Meta::unknown_fields_index>(msg));
  }
}

template <typename T, typename Buffer>
[[nodiscard]] expected<void, error> write_pb_root(const T& value, Buffer& out,
                                                  const write_options&) {
  using U = std::remove_cvref_t<T>;
  static_assert(refl::reflectable<U>,
                "Protobuf root type must be a reflectable message struct");
  std::vector<uint32_t> sizes;
  sizes.reserve(16);
  const size_t total = measure_pb_message(value, sizes);
  codec::byte_sink<Buffer> sink(out);
  sink.reserve(sink.size() + total);
  size_t size_idx = 0;
  write_pb_message(value, sizes, size_idx, sink);
  return {};
}

}  // namespace iguana::pb::detail
