#pragma once

#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ranges>
#include <span>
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
#include "iguana/core/utf8.hpp"
#include "iguana/pb/schema.hpp"
#include "iguana/pb/wire.hpp"
#include "refl/meta.hpp"

namespace iguana::pb::detail {

class small_size_vec {
 public:
  static constexpr size_t inline_cap = 32;

  small_size_vec() noexcept = default;
  small_size_vec(const small_size_vec&) = delete;
  small_size_vec& operator=(const small_size_vec&) = delete;

  ~small_size_vec() noexcept {
    if (ptr_ != inline_buf_) [[unlikely]] {
      free_overflow();
    }
  }

  [[nodiscard]] IGUANA_FORCE_INLINE size_t size() const noexcept {
    return count_;
  }

  IGUANA_FORCE_INLINE void push_back(uint32_t v) {
    if (count_ == cap_) [[unlikely]] {
      grow(count_ + 1);
    }
    ptr_[count_++] = v;
  }

  [[nodiscard]] IGUANA_FORCE_INLINE uint32_t& operator[](size_t idx) noexcept {
    return ptr_[idx];
  }

  [[nodiscard]] IGUANA_FORCE_INLINE uint32_t operator[](
      size_t idx) const noexcept {
    return ptr_[idx];
  }

  IGUANA_FORCE_INLINE void resize(size_t new_size) {
    if (new_size > cap_) [[unlikely]] {
      grow(new_size);
    }
    for (size_t i = count_; i < new_size; ++i) {
      ptr_[i] = 0;
    }
    count_ = new_size;
  }

 private:
  IGUANA_NOINLINE void grow(size_t min_cap) {
    size_t new_cap = cap_ * 2u;
    if (new_cap < min_cap) {
      new_cap = min_cap;
    }
    uint32_t* next = new uint32_t[new_cap];
    std::memcpy(next, ptr_, count_ * sizeof(uint32_t));
    if (ptr_ != inline_buf_) {
      delete[] ptr_;
    }
    ptr_ = next;
    cap_ = new_cap;
  }

  IGUANA_NOINLINE void free_overflow() noexcept { delete[] ptr_; }

  uint32_t inline_buf_[inline_cap];
  uint32_t* ptr_{inline_buf_};
  size_t count_{0};
  size_t cap_{inline_cap};
};

class pb_raw_writer {
 public:
  explicit pb_raw_writer(uint8_t* ptr) noexcept : ptr_(ptr) {}

  IGUANA_FORCE_INLINE void push_byte(uint8_t b) noexcept { *ptr_++ = b; }

  IGUANA_FORCE_INLINE void append_bytes(const void* data, size_t len) noexcept {
    if (len != 0) {
      std::memcpy(ptr_, data, len);
      ptr_ += len;
    }
  }

  IGUANA_FORCE_INLINE void append_bytes(std::string_view sv) noexcept {
    append_bytes(sv.data(), sv.size());
  }

  template <typename T>
  IGUANA_FORCE_INLINE void write_le(T val) noexcept {
    const T le = iguana::detail::to_little_endian(val);
    std::memcpy(ptr_, &le, sizeof(T));
    ptr_ += sizeof(T);
  }

  IGUANA_FORCE_INLINE void write_varint(uint64_t v) noexcept {
    encode_varint_raw(v, ptr_);
  }

  template <uint32_t Tag>
  IGUANA_FORCE_INLINE void write_const_tag() noexcept {
    if constexpr (Tag < 0x80u) {
      *ptr_++ = static_cast<uint8_t>(Tag);
    }
    else if constexpr (Tag < 0x4000u) {
      *ptr_++ = static_cast<uint8_t>((Tag & 0x7Fu) | 0x80u);
      *ptr_++ = static_cast<uint8_t>(Tag >> 7u);
    }
    else {
      constexpr auto tb = encoded_tag_bytes<Tag>::bytes;
      for (size_t i = 0; i < tb.size(); ++i) {
        *ptr_++ = tb[i];
      }
    }
  }

  [[nodiscard]] IGUANA_FORCE_INLINE uint8_t* ptr() const noexcept {
    return ptr_;
  }

 private:
  uint8_t* ptr_;
};

template <typename ElemT, encoding_mode Mode>
[[nodiscard]] consteval size_t fixed_elem_wire_size() noexcept {
  using U = std::remove_cvref_t<ElemT>;
  if constexpr (std::same_as<U, fixed32> || std::same_as<U, sfixed32> ||
                std::same_as<U, float>) {
    return 4;
  }
  else if constexpr (std::same_as<U, fixed64> || std::same_as<U, sfixed64> ||
                     std::same_as<U, double>) {
    return 8;
  }
  else if constexpr (Mode == encoding_mode::fixed &&
                     (sizeof(U) == 4 || sizeof(U) == 8)) {
    return sizeof(U);
  }
  else {
    return 0;
  }
}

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

template <encoding_mode Mode, typename T>
IGUANA_FORCE_INLINE void write_scalar_payload(const T& v,
                                              pb_raw_writer& writer) noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (std::same_as<U, sint32>) {
    writer.write_varint(encode_zigzag32(v.value));
  }
  else if constexpr (std::same_as<U, sint64>) {
    writer.write_varint(encode_zigzag64(v.value));
  }
  else if constexpr (std::same_as<U, fixed32> || std::same_as<U, sfixed32> ||
                     std::same_as<U, fixed64> || std::same_as<U, sfixed64>) {
    writer.write_le(v.value);
  }
  else if constexpr (std::same_as<U, float> || std::same_as<U, double>) {
    writer.write_le(v);
  }
  else if constexpr (Mode == encoding_mode::zigzag) {
    if constexpr (sizeof(U) <= 4) {
      writer.write_varint(encode_zigzag32(static_cast<int32_t>(v)));
    }
    else {
      writer.write_varint(encode_zigzag64(static_cast<int64_t>(v)));
    }
  }
  else if constexpr (Mode == encoding_mode::fixed) {
    writer.write_le(v);
  }
  else if constexpr (bool_type<U>) {
    writer.push_byte(v ? 1u : 0u);
  }
  else if constexpr (integral_type<U>) {
    writer.write_varint(to_varint_u64(v));
  }
  else if constexpr (enum_type<U>) {
    writer.write_varint(
        to_varint_u64(static_cast<std::underlying_type_t<U>>(v)));
  }
}

[[nodiscard]] IGUANA_NOINLINE inline bool check_pb_write_utf8_cold(
    std::string_view sv) noexcept {
  return iguana::detail::is_valid_utf8(sv);
}

struct custom_blob_store {
  std::vector<std::string>* blobs{nullptr};

  custom_blob_store() noexcept = default;
  custom_blob_store(const custom_blob_store&) = delete;
  custom_blob_store& operator=(const custom_blob_store&) = delete;

  ~custom_blob_store() noexcept {
    if (blobs) [[unlikely]] {
      delete blobs;
    }
  }

  [[nodiscard]] IGUANA_NOINLINE uint32_t push(std::string&& s) {
    if (!blobs) {
      blobs = new std::vector<std::string>();
    }
    blobs->push_back(std::move(s));
    return static_cast<uint32_t>(blobs->size());
  }

  [[nodiscard]] const std::string& get(uint32_t one_based_idx) const noexcept {
    return (*blobs)[one_based_idx - 1u];
  }
};

struct measure_diag {
  errc code{errc::ok};
  error custom_err{};
  custom_blob_store blobs{};
};

IGUANA_FORCE_INLINE void set_measure_err(measure_diag* diag, errc code) noexcept {
  if (diag && diag->code == errc::ok) {
    diag->code = code;
  }
}

[[nodiscard]] inline unexpected<error> make_measure_error(
    const measure_diag& diag) noexcept {
  if (diag.custom_err.code != errc::ok) {
    return unexpected<error>(diag.custom_err);
  }
  if (diag.code == errc::invalid_utf8) {
    return make_error(errc::invalid_utf8, 0,
                      "invalid UTF-8 in protobuf string field");
  }
  if (diag.code == errc::buffer_overflow) {
    return make_error(errc::buffer_overflow, 0,
                      "protobuf message size exceeds 2 GiB limit");
  }
  return make_error(errc::invalid_argument, 0,
                    "cannot serialize valueless std::variant");
}

template <bool ValidateUtf8 = false, typename T>
size_t measure_pb_message(const T& msg, small_size_vec& sizes,
                          measure_diag* diag = nullptr);

template <typename T, typename SizeVec>
void write_pb_message(const T& msg, const SizeVec& sizes, size_t& size_idx,
                      pb_raw_writer& writer,
                      const custom_blob_store* custom_blobs = nullptr);

template <encoding_mode Mode, bool OmitDefault, bool ValidateUtf8 = false,
          typename T>
size_t measure_pb_field(uint32_t field_no, const T& val,
                        small_size_vec& sizes,
                        measure_diag* diag = nullptr) {
  using U = std::remove_cvref_t<T>;
  constexpr wire_type wt = scalar_wire_type<U, Mode>();
  const size_t tag_sz = varint_size(make_tag(field_no, wt));

  if constexpr (has_pb_custom_writer<U>) {
    if constexpr (OmitDefault && has_pb_custom_is_default<U>) {
      if (custom_codec<U, format>::is_default(val)) {
        sizes.push_back(0);
        return 0;
      }
    }
    const size_t slot = sizes.size();
    sizes.push_back(0);
    std::string blob;
    codec::byte_sink<std::string> sink(blob);
    write_options custom_opts{ValidateUtf8};
    auto res = codec::invoke_custom_writer<format>(val, sink, custom_opts);
    if (!res) [[unlikely]] {
      if (diag && diag->code == errc::ok) {
        diag->custom_err = res.error();
        diag->code = diag->custom_err.code != errc::ok ? diag->custom_err.code
                                                       : errc::invalid_argument;
      }
      return 0;
    }
    sink.flush();
    if constexpr (OmitDefault && !has_pb_custom_is_default<U> &&
                  wt == wire_type::length_delimited) {
      if (blob.empty()) {
        return 0;
      }
    }
    if constexpr (wt == wire_type::length_delimited) {
      if (blob.size() > max_pb_message_size) [[unlikely]] {
        set_measure_err(diag, errc::buffer_overflow);
        return 0;
      }
    }
    const size_t payload_sz = blob.size();
    if (diag) {
      sizes[slot] = diag->blobs.push(std::move(blob));
    }
    if constexpr (wt == wire_type::length_delimited) {
      return tag_sz + varint_size(payload_sz) + payload_sz;
    }
    else {
      return tag_sz + payload_sz;
    }
  }
  else if constexpr (is_packed_eligible<U>()) {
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
    if constexpr (ValidateUtf8 && Mode != encoding_mode::bytes) {
      if (!check_pb_write_utf8_cold(sv)) [[unlikely]] {
        set_measure_err(diag, errc::invalid_utf8);
        return 0;
      }
    }
    if (sv.size() > max_pb_message_size) [[unlikely]] {
      set_measure_err(diag, errc::buffer_overflow);
      return 0;
    }
    return tag_sz + varint_size(sv.size()) + sv.size();
  }
  else if constexpr (pb_bytes_type<U>) {
    const size_t len = std::size(val);
    if constexpr (OmitDefault) {
      if (len == 0) {
        return 0;
      }
    }
    if (len > max_pb_message_size) [[unlikely]] {
      set_measure_err(diag, errc::buffer_overflow);
      return 0;
    }
    return tag_sz + varint_size(len) + len;
  }
  else if constexpr (optional_type<U> || smart_ptr_type<U>) {
    if (!val) {
      return 0;
    }
    return measure_pb_field<Mode, false, ValidateUtf8>(field_no, *val, sizes,
                                                       diag);
  }
  else if constexpr (pb_repeated_container<U>) {
    using elem_t = typename U::value_type;
    if constexpr (is_packed_eligible<elem_t>()) {
      if constexpr (std_array_type<U>) {
        if constexpr (std::tuple_size_v<U> == 0) {
          return 0;
        }
      }
      else if (val.empty()) {
        return 0;
      }
      constexpr size_t fixed_sz = fixed_elem_wire_size<elem_t, Mode>();
      if constexpr (fixed_sz > 0 && std::ranges::sized_range<U>) {
        const size_t elem_cnt = std::ranges::size(val);
        if (elem_cnt > max_pb_message_size / fixed_sz) [[unlikely]] {
          set_measure_err(diag, errc::buffer_overflow);
          return 0;
        }
        const size_t payload_sz = elem_cnt * fixed_sz;
        return tag_sz + varint_size(payload_sz) + payload_sz;
      }
      else {
        const size_t slot = sizes.size();
        sizes.push_back(0);
        size_t payload_sz = 0;
        for (const elem_t elem : val) {
          payload_sz += scalar_byte_size<Mode>(elem);
        }
        if (payload_sz > max_pb_message_size) [[unlikely]] {
          set_measure_err(diag, errc::buffer_overflow);
          return 0;
        }
        sizes[slot] = static_cast<uint32_t>(payload_sz);
        return tag_sz + varint_size(payload_sz) + payload_sz;
      }
    }
    else {
      size_t total = 0;
      for (const auto& elem : val) {
        total += measure_pb_field<Mode, false, ValidateUtf8>(field_no, elem,
                                                             sizes, diag);
      }
      if (total > max_pb_message_size) [[unlikely]] {
        set_measure_err(diag, errc::buffer_overflow);
        return 0;
      }
      return total;
    }
  }
  else if constexpr (map_container<U>) {
    static_assert(pb_valid_map_key<typename U::key_type>,
                  "protobuf map key must be integral, bool, or string");
    size_t total = 0;
    for (const auto& [k, v] : val) {
      const size_t slot = sizes.size();
      sizes.push_back(0);
      const size_t entry_sz =
          measure_pb_field<encoding_mode::normal, false, ValidateUtf8>(
              1, k, sizes, diag) +
          measure_pb_field<Mode, false, ValidateUtf8>(2, v, sizes, diag);
      if (entry_sz > max_pb_message_size) [[unlikely]] {
        set_measure_err(diag, errc::buffer_overflow);
        return 0;
      }
      sizes[slot] = static_cast<uint32_t>(entry_sz);
      total += tag_sz + varint_size(entry_sz) + entry_sz;
    }
    if (total > max_pb_message_size) [[unlikely]] {
      set_measure_err(diag, errc::buffer_overflow);
      return 0;
    }
    return total;
  }
  else if constexpr (refl::reflectable<U>) {
    const size_t slot = sizes.size();
    sizes.push_back(0);
    const size_t sub_sz = measure_pb_message<ValidateUtf8>(val, sizes, diag);
    if (sub_sz > max_pb_message_size) [[unlikely]] {
      set_measure_err(diag, errc::buffer_overflow);
      return 0;
    }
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

template <encoding_mode Mode, bool OmitDefault, uint32_t StaticTag = 0,
          typename T>
IGUANA_FORCE_INLINE void write_pb_field_tag(uint32_t field_no, wire_type wt,
                                            pb_raw_writer& writer) noexcept {
  if constexpr (StaticTag != 0) {
    (void)field_no;
    (void)wt;
    writer.template write_const_tag<StaticTag>();
  }
  else {
    writer.write_varint(make_tag(field_no, wt));
  }
}

template <encoding_mode Mode, bool OmitDefault, uint32_t StaticTag = 0,
          typename T, typename SizeVec>
void write_pb_field(uint32_t field_no, const T& val, const SizeVec& sizes,
                    size_t& size_idx, pb_raw_writer& writer,
                    const custom_blob_store* custom_blobs = nullptr) {
  using U = std::remove_cvref_t<T>;
  constexpr wire_type wt = scalar_wire_type<U, Mode>();

  if constexpr (has_pb_custom_writer<U>) {
    const uint32_t blob_idx = sizes[size_idx++];
    if (blob_idx == 0) {
      return;
    }
    const std::string& blob = custom_blobs->get(blob_idx);
    write_pb_field_tag<Mode, OmitDefault, StaticTag, T>(field_no, wt, writer);
    if constexpr (wt == wire_type::length_delimited) {
      writer.write_varint(blob.size());
    }
    writer.append_bytes(blob);
  }
  else if constexpr (is_packed_eligible<U>()) {
    if constexpr (OmitDefault) {
      if (is_pb_zero(val)) {
        return;
      }
    }
    write_pb_field_tag<Mode, OmitDefault, StaticTag, T>(field_no, wt, writer);
    write_scalar_payload<Mode>(val, writer);
  }
  else if constexpr (string_like<U>) {
    const std::string_view sv(val);
    if constexpr (OmitDefault) {
      if (sv.empty()) {
        return;
      }
    }
    write_pb_field_tag<Mode, OmitDefault, StaticTag, T>(
        field_no, wire_type::length_delimited, writer);
    writer.write_varint(sv.size());
    writer.append_bytes(sv);
  }
  else if constexpr (pb_bytes_type<U>) {
    const size_t len = std::size(val);
    if constexpr (OmitDefault) {
      if (len == 0) {
        return;
      }
    }
    write_pb_field_tag<Mode, OmitDefault, StaticTag, T>(
        field_no, wire_type::length_delimited, writer);
    writer.write_varint(len);
    if (len > 0) {
      writer.append_bytes(std::data(val), len);
    }
  }
  else if constexpr (optional_type<U> || smart_ptr_type<U>) {
    if (!val) {
      return;
    }
    write_pb_field<Mode, false, StaticTag>(field_no, *val, sizes, size_idx,
                                           writer, custom_blobs);
  }
  else if constexpr (pb_repeated_container<U>) {
    using elem_t = typename U::value_type;
    if constexpr (is_packed_eligible<elem_t>()) {
      if constexpr (std_array_type<U>) {
        if constexpr (std::tuple_size_v<U> == 0) {
          return;
        }
      }
      else if (val.empty()) {
        return;
      }
      constexpr size_t fixed_sz = fixed_elem_wire_size<elem_t, Mode>();
      if constexpr (fixed_sz > 0 && std::ranges::sized_range<U>) {
        const size_t payload_sz = std::ranges::size(val) * fixed_sz;
        write_pb_field_tag<Mode, OmitDefault, StaticTag, T>(
            field_no, wire_type::length_delimited, writer);
        writer.write_varint(payload_sz);
        if constexpr (std::endian::native == std::endian::little &&
                      std::ranges::contiguous_range<U> &&
                      sizeof(elem_t) == fixed_sz &&
                      std::is_trivially_copyable_v<elem_t>) {
          writer.append_bytes(std::ranges::data(val), payload_sz);
        }
        else {
          for (const elem_t elem : val) {
            write_scalar_payload<Mode>(elem, writer);
          }
        }
      }
      else {
        const uint32_t payload_sz = sizes[size_idx++];
        write_pb_field_tag<Mode, OmitDefault, StaticTag, T>(
            field_no, wire_type::length_delimited, writer);
        writer.write_varint(payload_sz);
        for (const elem_t elem : val) {
          write_scalar_payload<Mode>(elem, writer);
        }
      }
    }
    else {
      for (const auto& elem : val) {
        constexpr uint32_t elem_tag =
            (StaticTag != 0 &&
             scalar_wire_type<elem_t, Mode>() == wire_type::length_delimited)
                ? StaticTag
                : 0u;
        write_pb_field<Mode, false, elem_tag>(field_no, elem, sizes, size_idx,
                                              writer, custom_blobs);
      }
    }
  }
  else if constexpr (map_container<U>) {
    using key_t = typename U::key_type;
    using mapped_t = typename U::mapped_type;
    constexpr uint32_t k_tag =
        make_tag(1, scalar_wire_type<key_t, encoding_mode::normal>());
    constexpr uint32_t v_tag = make_tag(2, scalar_wire_type<mapped_t, Mode>());
    for (const auto& [k, v] : val) {
      const uint32_t entry_sz = sizes[size_idx++];
      write_pb_field_tag<Mode, OmitDefault, StaticTag, T>(
          field_no, wire_type::length_delimited, writer);
      writer.write_varint(entry_sz);
      write_pb_field<encoding_mode::normal, false, k_tag>(
          1, k, sizes, size_idx, writer, custom_blobs);
      write_pb_field<Mode, false, v_tag>(2, v, sizes, size_idx, writer,
                                         custom_blobs);
    }
  }
  else if constexpr (refl::reflectable<U>) {
    const uint32_t sub_sz = sizes[size_idx++];
    if (sub_sz == 0) {
      if constexpr (!OmitDefault) {
        write_pb_field_tag<Mode, OmitDefault, StaticTag, T>(
            field_no, wire_type::length_delimited, writer);
        writer.push_byte(0);
      }
      return;
    }
    write_pb_field_tag<Mode, OmitDefault, StaticTag, T>(
        field_no, wire_type::length_delimited, writer);
    writer.write_varint(sub_sz);
    write_pb_message(val, sizes, size_idx, writer, custom_blobs);
  }
}

template <typename Meta, size_t FieldIdx, typename VariantT>
consteval auto make_oneof_fn_table() noexcept {
  return []<size_t... As>(std::index_sequence<As...>) {
    return std::array<uint32_t, sizeof...(As)>{
        Meta::field_number_for(FieldIdx, As)...};
  }(std::make_index_sequence<std::variant_size_v<VariantT>>{});
}

template <bool ValidateUtf8, typename T>
size_t measure_pb_message(const T& msg, small_size_vec& sizes,
                          measure_diag* diag) {
  using U = std::remove_cvref_t<T>;
  using Meta = pb_meta<U>;
  size_t total = 0;

  refl::for_each_field(msg, [&](const auto& field, auto info) {
    constexpr size_t I = decltype(info)::index;
    using FT = std::remove_cvref_t<decltype(field)>;
    if constexpr (!decltype(info)::template has_attr<unknown_fields_t>) {
      constexpr encoding_mode mode = Meta::template mode_for<I>();
      if constexpr (variant_type<FT>) {
        if (field.valueless_by_exception()) [[unlikely]] {
          set_measure_err(diag, errc::invalid_argument);
          return;
        }
        const size_t active = field.index();
        constexpr auto fn_table = make_oneof_fn_table<Meta, I, FT>();
        std::visit(
            [&](const auto& alt) {
              using AltT = std::remove_cvref_t<decltype(alt)>;
              if constexpr (!std::same_as<AltT, std::monostate>) {
                total += measure_pb_field<mode, false, ValidateUtf8>(
                    fn_table[active], alt, sizes, diag);
              }
            },
            field);
      }
      else {
        constexpr uint32_t fn = Meta::field_number_for(I, 0);
        total += measure_pb_field<mode, true, ValidateUtf8>(fn, field, sizes,
                                                            diag);
      }
    }
  });

  if constexpr (Meta::has_unknown_fields) {
    total += refl::meta<U>::template get<*Meta::unknown_fields_index>(msg).size();
  }
  if (total > max_pb_message_size) [[unlikely]] {
    set_measure_err(diag, errc::buffer_overflow);
    return 0;
  }
  return total;
}

template <typename T, typename SizeVec>
void write_pb_message(const T& msg, const SizeVec& sizes, size_t& size_idx,
                      pb_raw_writer& writer,
                      const custom_blob_store* custom_blobs) {
  using U = std::remove_cvref_t<T>;
  using Meta = pb_meta<U>;

  refl::for_each_field(msg, [&](const auto& field, auto info) {
    constexpr size_t I = decltype(info)::index;
    using FT = std::remove_cvref_t<decltype(field)>;
    if constexpr (!decltype(info)::template has_attr<unknown_fields_t>) {
      constexpr encoding_mode mode = Meta::template mode_for<I>();
      if constexpr (variant_type<FT>) {
        if (!field.valueless_by_exception()) [[likely]] {
          const size_t active = field.index();
          constexpr auto fn_table = make_oneof_fn_table<Meta, I, FT>();
          std::visit(
              [&](const auto& alt) {
                using AltT = std::remove_cvref_t<decltype(alt)>;
                if constexpr (!std::same_as<AltT, std::monostate>) {
                  write_pb_field<mode, false, 0>(fn_table[active], alt, sizes,
                                                 size_idx, writer,
                                                 custom_blobs);
                }
              },
              field);
        }
      }
      else {
        constexpr uint32_t fn = Meta::field_number_for(I, 0);
        constexpr uint32_t static_tag =
            make_tag(fn, scalar_wire_type<FT, mode>());
        write_pb_field<mode, true, static_tag>(fn, field, sizes, size_idx,
                                               writer, custom_blobs);
      }
    }
  });

  if constexpr (Meta::has_unknown_fields) {
    writer.append_bytes(
        refl::meta<U>::template get<*Meta::unknown_fields_index>(msg));
  }
}

template <typename T>
[[nodiscard]] size_t measure_pb_root(const T& value,
                                     const write_options& opts = {}) {
  using U = std::remove_cvref_t<T>;
  static_assert(refl::reflectable<U>,
                "Protobuf root type must be a reflectable message struct");
  small_size_vec sizes;
  if (opts.validate_utf8) [[unlikely]] {
    return measure_pb_message<true>(value, sizes);
  }
  return measure_pb_message<false>(value, sizes);
}

template <typename T>
[[nodiscard]] consteval size_t flat_scalar_field_max_bytes() noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (has_pb_custom<U>) {
    return 0;
  }
  else if constexpr (bool_type<U>) {
    return 1;
  }
  else if constexpr (std::same_as<U, fixed32> || std::same_as<U, sfixed32> ||
                     std::same_as<U, float>) {
    return 4;
  }
  else if constexpr (std::same_as<U, fixed64> || std::same_as<U, sfixed64> ||
                     std::same_as<U, double>) {
    return 8;
  }
  else if constexpr (is_packed_eligible<U>()) {
    return 10;
  }
  else {
    return 0;
  }
}

template <typename T>
[[nodiscard]] consteval size_t flat_msg_max_bytes() noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (!refl::reflectable<U>) {
    return 0;
  }
  else {
    using Meta = pb_meta<U>;
    if constexpr (Meta::has_unknown_fields) {
      return 0;
    }
    constexpr size_t count = refl::meta<U>::count;
    bool ok = true;
    size_t max_bytes = 0;
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      (([&] {
         using FI = refl::meta<U>::template field_info<Is>;
         using FT = typename FI::value_type;
         [[maybe_unused]] constexpr size_t payload_max =
             flat_scalar_field_max_bytes<FT>();
         if constexpr (payload_max == 0) {
           ok = false;
         }
         else {
           constexpr uint32_t fn = Meta::field_number_for(Is, 0);
           constexpr wire_type wt =
               scalar_wire_type<FT, Meta::template mode_for<Is>()>();
           max_bytes += varint_size(make_tag(fn, wt)) + payload_max;
         }
       })(),
       ...);
    }(std::make_index_sequence<count>{});
    return ok ? max_bytes : 0;
  }
}

template <typename T>
[[nodiscard]] IGUANA_FORCE_INLINE expected<size_t, error> write_pb_to_span(
    const T& value, std::span<std::byte> dst) {
  using U = std::remove_cvref_t<T>;
  static_assert(refl::reflectable<U>,
                "Protobuf root type must be a reflectable message struct");
  constexpr size_t flat_max = flat_msg_max_bytes<U>();
  if constexpr (flat_max > 0) {
    if (dst.size() >= flat_max) [[likely]] {
      auto* base = reinterpret_cast<uint8_t*>(dst.data());
      pb_raw_writer writer(base);
      struct empty_sizes {
        uint32_t operator[](size_t) const noexcept { return 0; }
      } unused_sizes;
      size_t unused_idx = 0;
      write_pb_message(value, unused_sizes, unused_idx, writer);
      return static_cast<size_t>(writer.ptr() - base);
    }
  }
  small_size_vec sizes;
  measure_diag diag{};
  const size_t total = measure_pb_message<false>(value, sizes, &diag);
  if (diag.code != errc::ok) [[unlikely]] {
    return make_measure_error(diag);
  }
  if (total > dst.size()) [[unlikely]] {
    return make_error(errc::buffer_overflow, 0,
                      "output span is smaller than serialized protobuf size");
  }
  if (total > 0) {
    pb_raw_writer writer(reinterpret_cast<uint8_t*>(dst.data()));
    size_t size_idx = 0;
    write_pb_message(value, sizes, size_idx, writer,
                     diag.blobs.blobs ? &diag.blobs : nullptr);
  }
  return total;
}

template <typename T, typename Buffer>
[[nodiscard]] IGUANA_FORCE_INLINE expected<void, error> write_pb_root(
    const T& value, Buffer& out, const write_options& opts) {
  using U = std::remove_cvref_t<T>;
  static_assert(refl::reflectable<U>,
                "Protobuf root type must be a reflectable message struct");

  constexpr size_t flat_max = flat_msg_max_bytes<U>();
  if constexpr (flat_max > 0 && flat_max <= 256u &&
                std::same_as<Buffer, std::string>) {
#if defined(__cpp_lib_string_resize_and_overwrite) && \
    __cpp_lib_string_resize_and_overwrite >= 202110L
    const size_t old_size = out.size();
    if (out.capacity() - old_size >= flat_max) [[likely]] {
      out.resize_and_overwrite(
          old_size + flat_max, [&](char* buf, size_t) noexcept {
            auto* base = reinterpret_cast<uint8_t*>(buf + old_size);
            pb_raw_writer writer(base);
            struct empty_sizes {
              uint32_t operator[](size_t) const noexcept { return 0; }
            } unused_sizes;
            size_t unused_idx = 0;
            write_pb_message(value, unused_sizes, unused_idx, writer);
            return old_size + static_cast<size_t>(writer.ptr() - base);
          });
      return {};
    }
#endif
    uint8_t stack_buf[flat_max];
    pb_raw_writer writer(stack_buf);
    struct empty_sizes {
      uint32_t operator[](size_t) const noexcept { return 0; }
    } unused_sizes;
    size_t unused_idx = 0;
    write_pb_message(value, unused_sizes, unused_idx, writer);
    const size_t total = static_cast<size_t>(writer.ptr() - stack_buf);
    if (total > 0) {
      out.append(reinterpret_cast<const char*>(stack_buf), total);
    }
    return {};
  }

  small_size_vec sizes;
  measure_diag diag{};
  const size_t total = opts.validate_utf8
                           ? measure_pb_message<true>(value, sizes, &diag)
                           : measure_pb_message<false>(value, sizes, &diag);
  if (diag.code != errc::ok) [[unlikely]] {
    return make_measure_error(diag);
  }
  if (total == 0) {
    return {};
  }
  const custom_blob_store* custom_blobs =
      diag.blobs.blobs ? &diag.blobs : nullptr;
  if constexpr (std::same_as<Buffer, std::string>) {
    const size_t old_size = out.size();
#if defined(__cpp_lib_string_resize_and_overwrite) && \
    __cpp_lib_string_resize_and_overwrite >= 202110L
    out.resize_and_overwrite(
        old_size + total, [&](char* buf, size_t) noexcept {
          pb_raw_writer writer(reinterpret_cast<uint8_t*>(buf + old_size));
          size_t size_idx = 0;
          write_pb_message(value, sizes, size_idx, writer, custom_blobs);
          return old_size + total;
        });
#else
    if (total <= 512u) {
      uint8_t stack_buf[512];
      pb_raw_writer writer(stack_buf);
      size_t size_idx = 0;
      write_pb_message(value, sizes, size_idx, writer, custom_blobs);
      out.append(reinterpret_cast<const char*>(stack_buf), total);
    }
    else {
      out.resize(old_size + total);
      pb_raw_writer writer(reinterpret_cast<uint8_t*>(out.data() + old_size));
      size_t size_idx = 0;
      write_pb_message(value, sizes, size_idx, writer, custom_blobs);
    }
#endif
  }
  else if constexpr (std::ranges::contiguous_range<Buffer> &&
                     requires(Buffer& b, size_t n) {
                       b.resize(n);
                       b.data();
                     }) {
    const size_t old_size = out.size();
    out.resize(old_size + total);
    pb_raw_writer writer(reinterpret_cast<uint8_t*>(out.data() + old_size));
    size_t size_idx = 0;
    write_pb_message(value, sizes, size_idx, writer, custom_blobs);
  }
  else {
    std::vector<uint8_t> tmp(total);
    pb_raw_writer writer(tmp.data());
    size_t size_idx = 0;
    write_pb_message(value, sizes, size_idx, writer, custom_blobs);
    codec::byte_sink<Buffer> sink(out);
    sink.append_bytes(tmp.data(), total);
    sink.flush();
  }
  return {};
}

}  // namespace iguana::pb::detail
