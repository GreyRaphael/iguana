#pragma once

#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "iguana/codec/cursor.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/core/utf8.hpp"
#include "iguana/pb/schema.hpp"
#include "iguana/pb/wire.hpp"
#include "refl/meta.hpp"

namespace iguana::pb::detail {

template <typename Container>
inline void grow_reserve_for(Container& c, size_t add) {
  const size_t needed = c.size() + add;
  if (needed > c.capacity()) {
    const size_t cap = c.capacity();
    const size_t doubled =
        cap <= (std::numeric_limits<size_t>::max() / 2u) ? cap * 2u : needed;
    c.reserve(doubled > needed ? doubled : needed);
  }
}

template <typename ElemT, encoding_mode Mode>
[[nodiscard]] consteval size_t fixed_read_elem_wire_size() noexcept {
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

template <encoding_mode Mode, typename T>
[[nodiscard]] IGUANA_FORCE_INLINE bool try_read_scalar_payload(
    const std::byte*& p, const std::byte* end, T& val, errc& err) noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (std::same_as<U, sint32>) {
    uint64_t v = 0;
    if (!try_decode_varint(p, end, v, err)) [[unlikely]] {
      return false;
    }
    val.value = decode_zigzag32(static_cast<uint32_t>(v));
    return true;
  }
  else if constexpr (std::same_as<U, sint64>) {
    uint64_t v = 0;
    if (!try_decode_varint(p, end, v, err)) [[unlikely]] {
      return false;
    }
    val.value = decode_zigzag64(v);
    return true;
  }
  else if constexpr (std::same_as<U, fixed32> || std::same_as<U, sfixed32> ||
                     std::same_as<U, fixed64> || std::same_as<U, sfixed64>) {
    using VT = typename U::value_type;
    if (static_cast<size_t>(end - p) < sizeof(VT)) [[unlikely]] {
      err = errc::truncated_data;
      return false;
    }
    VT raw{};
    std::memcpy(&raw, p, sizeof(VT));
    p += sizeof(VT);
    val.value = iguana::detail::from_little_endian(raw);
    return true;
  }
  else if constexpr (std::same_as<U, float> || std::same_as<U, double>) {
    if (static_cast<size_t>(end - p) < sizeof(U)) [[unlikely]] {
      err = errc::truncated_data;
      return false;
    }
    U raw{};
    std::memcpy(&raw, p, sizeof(U));
    p += sizeof(U);
    val = iguana::detail::from_little_endian(raw);
    return true;
  }
  else if constexpr (Mode == encoding_mode::zigzag) {
    uint64_t v = 0;
    if (!try_decode_varint(p, end, v, err)) [[unlikely]] {
      return false;
    }
    if constexpr (sizeof(U) <= 4) {
      val = static_cast<U>(decode_zigzag32(static_cast<uint32_t>(v)));
    }
    else {
      val = static_cast<U>(decode_zigzag64(v));
    }
    return true;
  }
  else if constexpr (Mode == encoding_mode::fixed) {
    if (static_cast<size_t>(end - p) < sizeof(U)) [[unlikely]] {
      err = errc::truncated_data;
      return false;
    }
    U raw{};
    std::memcpy(&raw, p, sizeof(U));
    p += sizeof(U);
    val = iguana::detail::from_little_endian(raw);
    return true;
  }
  else if constexpr (bool_type<U>) {
    uint64_t v = 0;
    if (!try_decode_varint(p, end, v, err)) [[unlikely]] {
      return false;
    }
    val = (v != 0);
    return true;
  }
  else if constexpr (integral_type<U>) {
    uint64_t v = 0;
    if (!try_decode_varint(p, end, v, err)) [[unlikely]] {
      return false;
    }
    val = static_cast<U>(v);
    return true;
  }
  else if constexpr (enum_type<U>) {
    uint64_t v = 0;
    if (!try_decode_varint(p, end, v, err)) [[unlikely]] {
      return false;
    }
    val = static_cast<U>(static_cast<std::underlying_type_t<U>>(v));
    return true;
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported scalar type in pb::reader");
    err = errc::unsupported_type;
    return false;
  }
}

template <encoding_mode Mode, typename T>
[[nodiscard]] inline expected<void, error> read_scalar_payload(
    codec::binary_cursor& cur, T& val) noexcept {
  const std::byte* p = cur.cur();
  errc err{};
  if (!try_read_scalar_payload<Mode>(p, cur.end(), val, err)) [[unlikely]] {
    cur.restore(p);
    return cur.make_err(err, "failed to decode scalar payload");
  }
  cur.restore(p);
  return {};
}

template <bool ValidateUtf8 = false, typename T>
[[nodiscard]] expected<void, error> read_pb_message(codec::binary_cursor& cur,
                                                    T& msg,
                                                    const read_options& opts,
                                                    uint32_t depth);

[[nodiscard]] IGUANA_NOINLINE inline expected<void, error>
validate_pb_utf8_cold(std::string_view sv, size_t off) noexcept {
  if (!iguana::detail::is_valid_utf8(sv)) {
    return make_error(errc::invalid_utf8, off,
                      "invalid UTF-8 in protobuf string field");
  }
  return {};
}

template <typename Container, typename Elem>
IGUANA_FORCE_INLINE void insert_pb_elem(Container& c, Elem&& elem) {
  if constexpr (sequence_container<Container>) {
    c.push_back(std::forward<Elem>(elem));
  }
  else {
    c.insert(std::forward<Elem>(elem));
  }
}

template <encoding_mode Mode, bool ValidateUtf8 = false, typename T>
[[nodiscard]] expected<void, error> read_pb_field(
    codec::binary_cursor& cur, wire_type wt, uint32_t field_no, T& val,
    const read_options& opts, uint32_t depth);

template <encoding_mode Mode, bool ValidateUtf8, typename T>
[[nodiscard]] expected<void, error> read_pb_fixed_array(
    codec::binary_cursor& cur, wire_type wt, uint32_t field_no, T& val,
    const read_options& opts, uint32_t depth, size_t& arr_pos) {
  using U = std::remove_cvref_t<T>;
  using elem_t = typename U::value_type;
  constexpr size_t N = std::tuple_size_v<U>;

  if constexpr (is_packed_eligible<elem_t>()) {
    constexpr wire_type elem_wt = scalar_wire_type<elem_t, Mode>();
    if (wt == wire_type::length_delimited) {
      const std::byte* p = cur.cur();
      const std::byte* err_pos = p;
      size_t sub_len = 0;
      errc err{};
      if (!try_decode_length(p, cur.end(), sub_len, err, err_pos)) [[unlikely]] {
        cur.restore(p);
        return make_error(err, static_cast<size_t>(err_pos - cur.begin()),
                          "invalid packed field length");
      }
      const std::byte* sub_p = p;
      const std::byte* const sub_end = p + sub_len;
      cur.restore(sub_end);

      if constexpr (elem_wt == wire_type::fixed32 ||
                    elem_wt == wire_type::fixed64) {
        constexpr size_t elem_sz =
            (elem_wt == wire_type::fixed32) ? 4u : 8u;
        if (sub_len % elem_sz != 0) [[unlikely]] {
          return make_error(
              errc::invalid_packed_length,
              static_cast<size_t>(sub_p - cur.begin()),
              elem_sz == 4u ? "invalid packed fixed32 byte length"
                            : "invalid packed fixed64 byte length");
        }
        const size_t count = sub_len / elem_sz;
        if (count > N - arr_pos) [[unlikely]] {
          return make_error(errc::type_mismatch,
                            static_cast<size_t>(sub_p - cur.begin()),
                            "protobuf packed elements exceed std::array size");
        }
        constexpr size_t bulk_sz = fixed_read_elem_wire_size<elem_t, Mode>();
        if constexpr (bulk_sz > 0 &&
                      std::endian::native == std::endian::little &&
                      sizeof(elem_t) == bulk_sz &&
                      std::is_trivially_copyable_v<elem_t>) {
          if (sub_len > 0) {
            std::memcpy(val.data() + arr_pos, sub_p, sub_len);
          }
          arr_pos += count;
          return {};
        }
        else {
          while (sub_p < sub_end) {
            elem_t elem{};
            if (!try_read_scalar_payload<Mode>(sub_p, sub_end, elem, err))
                [[unlikely]] {
              return make_error(err, static_cast<size_t>(sub_p - cur.begin()),
                                "failed to decode packed fixed element");
            }
            val[arr_pos++] = std::move(elem);
          }
          return {};
        }
      }
      else {
        while (sub_p < sub_end) {
          if (arr_pos >= N) [[unlikely]] {
            return make_error(errc::type_mismatch,
                              static_cast<size_t>(sub_p - cur.begin()),
                              "protobuf packed elements exceed std::array size");
          }
          elem_t elem{};
          if (!try_read_scalar_payload<Mode>(sub_p, sub_end, elem, err))
              [[unlikely]] {
            return make_error(err, static_cast<size_t>(sub_p - cur.begin()),
                              "failed to decode packed varint element");
          }
          val[arr_pos++] = std::move(elem);
        }
        return {};
      }
    }
    if (wt == elem_wt) {
      if (arr_pos >= N) [[unlikely]] {
        return cur.make_err(errc::type_mismatch,
                            "protobuf repeated scalar exceeds std::array size");
      }
      const std::byte* p = cur.cur();
      elem_t elem{};
      errc err{};
      if (!try_read_scalar_payload<Mode>(p, cur.end(), elem, err))
          [[unlikely]] {
        cur.restore(p);
        return cur.make_err(err, "failed to decode repeated scalar element");
      }
      cur.restore(p);
      val[arr_pos++] = std::move(elem);
      return {};
    }
    return cur.make_err(errc::wire_type_mismatch,
                        "wire type mismatch for repeated scalar field");
  }
  else {
    if (wt != wire_type::length_delimited) [[unlikely]] {
      return cur.make_err(
          errc::wire_type_mismatch,
          "expected length_delimited wire type for repeated field");
    }
    if (arr_pos >= N) [[unlikely]] {
      return cur.make_err(errc::type_mismatch,
                          "protobuf repeated elements exceed std::array size");
    }
    elem_t elem{};
    auto r = read_pb_field<Mode, ValidateUtf8>(cur, wt, field_no, elem, opts,
                                               depth);
    if (!r) return r;
    val[arr_pos++] = std::move(elem);
    return {};
  }
}

template <encoding_mode Mode, bool ValidateUtf8, typename T>
[[nodiscard]] expected<void, error> read_pb_fixed_array_wrapper(
    codec::binary_cursor& cur, wire_type wt, uint32_t field_no, T& val,
    const read_options& opts, uint32_t depth, size_t& arr_pos) {
  using U = std::remove_cvref_t<T>;
  if constexpr (optional_type<U>) {
    if (!val.has_value()) {
      val.emplace();
      arr_pos = 0;
    }
    return read_pb_fixed_array_wrapper<Mode, ValidateUtf8>(
        cur, wt, field_no, *val, opts, depth, arr_pos);
  }
  else if constexpr (unique_ptr_type<U>) {
    if (!val) {
      val = std::make_unique<typename U::element_type>();
      arr_pos = 0;
    }
    return read_pb_fixed_array_wrapper<Mode, ValidateUtf8>(
        cur, wt, field_no, *val, opts, depth, arr_pos);
  }
  else if constexpr (shared_ptr_type<U>) {
    if (!val) {
      val = std::make_shared<typename U::element_type>();
      arr_pos = 0;
    }
    return read_pb_fixed_array_wrapper<Mode, ValidateUtf8>(
        cur, wt, field_no, *val, opts, depth, arr_pos);
  }
  else {
    return read_pb_fixed_array<Mode, ValidateUtf8>(cur, wt, field_no, val, opts,
                                                   depth, arr_pos);
  }
}

template <encoding_mode Mode, bool ValidateUtf8, typename T>
[[nodiscard]] expected<void, error> read_pb_field(
    codec::binary_cursor& cur, wire_type wt, uint32_t field_no, T& val,
    const read_options& opts, uint32_t depth) {
  using U = std::remove_cvref_t<T>;

  if constexpr (has_pb_custom_reader<U>) {
    constexpr wire_type expected_wt = custom_pb_wire_type<U>();
    if (wt != expected_wt) [[unlikely]] {
      return cur.make_err(errc::wire_type_mismatch,
                          "wire type mismatch for custom protobuf field");
    }
    if constexpr (expected_wt == wire_type::length_delimited) {
      const std::byte* p = cur.cur();
      const std::byte* err_pos = p;
      size_t len = 0;
      errc err{};
      if (!try_decode_length(p, cur.end(), len, err, err_pos)) [[unlikely]] {
        cur.restore(p);
        return make_error(err, static_cast<size_t>(err_pos - cur.begin()),
                          "invalid custom protobuf field length");
      }
      codec::binary_cursor sub(cur.begin(), p, p + len);
      cur.restore(p + len);
      return codec::invoke_custom_reader<format>(val, sub, opts);
    }
    else {
      return codec::invoke_custom_reader<format>(val, cur, opts);
    }
  }
  else if constexpr (is_packed_eligible<U>()) {
    if (wt != scalar_wire_type<U, Mode>()) [[unlikely]] {
      return cur.make_err(errc::wire_type_mismatch,
                          "wire type mismatch for scalar field");
    }
    const std::byte* p = cur.cur();
    errc err{};
    if (!try_read_scalar_payload<Mode>(p, cur.end(), val, err)) [[unlikely]] {
      cur.restore(p);
      return cur.make_err(err, "failed to decode scalar field");
    }
    cur.restore(p);
    return {};
  }
  else if constexpr (string_like<U>) {
    if (wt != wire_type::length_delimited) [[unlikely]] {
      return cur.make_err(errc::wire_type_mismatch,
                          "expected length_delimited wire type for string");
    }
    const std::byte* p = cur.cur();
    const std::byte* err_pos = p;
    size_t len = 0;
    errc err{};
    if (!try_decode_length(p, cur.end(), len, err, err_pos)) [[unlikely]] {
      cur.restore(p);
      return make_error(err, static_cast<size_t>(err_pos - cur.begin()),
                        "invalid protobuf string length");
    }
    const std::string_view sv(reinterpret_cast<const char*>(p), len);
    cur.restore(p + len);
    if constexpr (ValidateUtf8 && Mode != encoding_mode::bytes) {
      auto u8 = validate_pb_utf8_cold(sv, static_cast<size_t>(p - cur.begin()));
      if (!u8) [[unlikely]] {
        return u8;
      }
    }
    if constexpr (string_view_type<U>) {
      val = sv;
    }
    else {
      val.assign(sv);
    }
    return {};
  }
  else if constexpr (pb_bytes_type<U>) {
    if (wt != wire_type::length_delimited) [[unlikely]] {
      return cur.make_err(errc::wire_type_mismatch,
                          "expected length_delimited wire type for bytes");
    }
    const std::byte* p = cur.cur();
    const std::byte* err_pos = p;
    size_t len = 0;
    errc err{};
    if (!try_decode_length(p, cur.end(), len, err, err_pos)) [[unlikely]] {
      cur.restore(p);
      return make_error(err, static_cast<size_t>(err_pos - cur.begin()),
                        "invalid protobuf bytes length");
    }
    cur.restore(p + len);
    if constexpr (span_type<U>) {
      if constexpr (std::same_as<typename U::element_type, const std::byte>) {
        if constexpr (U::extent != std::dynamic_extent) {
          if (len != U::extent) {
            return make_error(errc::type_mismatch,
                              static_cast<size_t>(p - cur.begin()),
                              "protobuf bytes length mismatch for fixed span");
          }
          val = U(p, U::extent);
        }
        else {
          val = U(p, len);
        }
        return {};
      }
      else {
        if (val.size() != len) {
          return make_error(errc::type_mismatch,
                            static_cast<size_t>(p - cur.begin()),
                            "protobuf bytes length mismatch for span");
        }
        if (len > 0) {
          std::memcpy(val.data(), p, len);
        }
        return {};
      }
    }
    else if constexpr (is_byte_array<U>::value) {
      if (val.size() != len) {
        return make_error(errc::type_mismatch,
                          static_cast<size_t>(p - cur.begin()),
                          "protobuf bytes length mismatch for std::array");
      }
      if (len > 0) {
        std::memcpy(val.data(), p, len);
      }
      return {};
    }
    else {
      val.assign(p, p + len);
      return {};
    }
  }
  else if constexpr (optional_type<U>) {
    if (!val.has_value()) {
      val.emplace();
    }
    return read_pb_field<Mode, ValidateUtf8>(cur, wt, field_no, *val, opts,
                                             depth);
  }
  else if constexpr (unique_ptr_type<U>) {
    if (!val) {
      val = std::make_unique<typename U::element_type>();
    }
    return read_pb_field<Mode, ValidateUtf8>(cur, wt, field_no, *val, opts,
                                             depth);
  }
  else if constexpr (shared_ptr_type<U>) {
    if (!val) {
      val = std::make_shared<typename U::element_type>();
    }
    return read_pb_field<Mode, ValidateUtf8>(cur, wt, field_no, *val, opts,
                                             depth);
  }
  else if constexpr (sequence_container<U> || set_container<U>) {
    using elem_t = typename U::value_type;
    if constexpr (is_packed_eligible<elem_t>()) {
      constexpr wire_type elem_wt = scalar_wire_type<elem_t, Mode>();
      if (wt == wire_type::length_delimited) {
        const std::byte* p = cur.cur();
        const std::byte* err_pos = p;
        size_t sub_len = 0;
        errc err{};
        if (!try_decode_length(p, cur.end(), sub_len, err, err_pos))
            [[unlikely]] {
          cur.restore(p);
          return make_error(err, static_cast<size_t>(err_pos - cur.begin()),
                            "invalid packed field length");
        }
        const std::byte* sub_p = p;
        const std::byte* const sub_end = p + sub_len;
        cur.restore(sub_end);

        if constexpr (elem_wt == wire_type::fixed32 ||
                      elem_wt == wire_type::fixed64) {
          constexpr size_t elem_sz =
              (elem_wt == wire_type::fixed32) ? 4u : 8u;
          if (sub_len % elem_sz != 0) [[unlikely]] {
            return make_error(
                errc::invalid_packed_length,
                static_cast<size_t>(sub_p - cur.begin()),
                elem_sz == 4u ? "invalid packed fixed32 byte length"
                              : "invalid packed fixed64 byte length");
          }
          const size_t count = sub_len / elem_sz;
          constexpr size_t bulk_sz = fixed_read_elem_wire_size<elem_t, Mode>();
          if constexpr (bulk_sz > 0 &&
                        std::endian::native == std::endian::little &&
                        std::same_as<U, std::vector<elem_t>> &&
                        sizeof(elem_t) == bulk_sz &&
                        std::is_trivially_copyable_v<elem_t>) {
            const size_t old_sz = val.size();
            val.resize(old_sz + count);
            if (sub_len > 0) {
              std::memcpy(val.data() + old_sz, sub_p, sub_len);
            }
            return {};
          }
          else {
            if constexpr (requires { val.reserve(size_t{}); val.capacity(); }) {
              grow_reserve_for(val, count);
            }
            while (sub_p < sub_end) {
              elem_t elem{};
              if (!try_read_scalar_payload<Mode>(sub_p, sub_end, elem, err))
                  [[unlikely]] {
                return make_error(err,
                                  static_cast<size_t>(sub_p - cur.begin()),
                                  "failed to decode packed fixed element");
              }
              insert_pb_elem(val, std::move(elem));
            }
            return {};
          }
        }
        else {
          if constexpr (requires { val.reserve(size_t{}); val.capacity(); }) {
            size_t count = 0;
            for (size_t i = 0; i < sub_len; ++i) {
              count += static_cast<size_t>(
                  std::to_integer<uint8_t>(sub_p[i]) < 0x80u);
            }
            grow_reserve_for(val, count);
          }
          while (sub_p < sub_end) {
            elem_t elem{};
            if (!try_read_scalar_payload<Mode>(sub_p, sub_end, elem, err))
                [[unlikely]] {
              return make_error(err, static_cast<size_t>(sub_p - cur.begin()),
                                "failed to decode packed varint element");
            }
            insert_pb_elem(val, std::move(elem));
          }
          return {};
        }
      }
      if (wt == elem_wt) {
        const std::byte* p = cur.cur();
        elem_t elem{};
        errc err{};
        if (!try_read_scalar_payload<Mode>(p, cur.end(), elem, err))
            [[unlikely]] {
          cur.restore(p);
          return cur.make_err(err, "failed to decode repeated scalar element");
        }
        cur.restore(p);
        insert_pb_elem(val, std::move(elem));
        return {};
      }
      return cur.make_err(errc::wire_type_mismatch,
                          "wire type mismatch for repeated scalar field");
    }
    else {
      if (wt != wire_type::length_delimited) [[unlikely]] {
        return cur.make_err(
            errc::wire_type_mismatch,
            "expected length_delimited wire type for repeated field");
      }
      elem_t elem{};
      auto r = read_pb_field<Mode, ValidateUtf8>(cur, wt, field_no, elem, opts,
                                                 depth);
      if (!r) return r;
      insert_pb_elem(val, std::move(elem));
      return {};
    }
  }
  else if constexpr (std_array_type<U>) {
    size_t local_pos = 0;
    return read_pb_fixed_array<Mode, ValidateUtf8>(cur, wt, field_no, val, opts,
                                                   depth, local_pos);
  }
  else if constexpr (map_container<U>) {
    using key_t = typename U::key_type;
    using mapped_t = typename U::mapped_type;
    static_assert(pb_valid_map_key<key_t>,
                  "protobuf map key must be integral, bool, or string");
    if (wt != wire_type::length_delimited) [[unlikely]] {
      return cur.make_err(errc::wire_type_mismatch,
                          "expected length_delimited wire type for map entry");
    }
    auto len_res = decode_length(cur);
    if (!len_res) return unexpected<error>(len_res.error());
    auto sub_res = cur.sub_cursor(*len_res);
    if (!sub_res) return unexpected<error>(sub_res.error());
    auto& sub = *sub_res;

    key_t k{};
    mapped_t v{};
    [[maybe_unused]] size_t mapped_arr_pos = 0;

    while (!sub.eof()) {
      auto tag_res = decode_tag(sub);
      if (!tag_res) return unexpected<error>(tag_res.error());
      if (tag_res->field_number == 1 &&
          tag_res->type == scalar_wire_type<key_t, encoding_mode::normal>()) {
        auto r = read_pb_field<encoding_mode::normal, ValidateUtf8>(
            sub, tag_res->type, 1, k, opts, depth + 1);
        if (!r) return r;
      }
      else if (tag_res->field_number == 2 &&
               tag_res->type == scalar_wire_type<mapped_t, Mode>()) {
        if constexpr (contains_fixed_array<mapped_t>()) {
          auto r = read_pb_fixed_array_wrapper<Mode, ValidateUtf8>(
              sub, tag_res->type, 2, v, opts, depth + 1, mapped_arr_pos);
          if (!r) return r;
        }
        else {
          auto r = read_pb_field<Mode, ValidateUtf8>(sub, tag_res->type, 2, v,
                                                     opts, depth + 1);
          if (!r) return r;
        }
      }
      else {
        auto sk = skip_unknown_field(sub, tag_res->type, tag_res->field_number,
                                     depth + 1, opts.max_depth);
        if (!sk) return sk;
      }
    }
    val.insert_or_assign(std::move(k), std::move(v));
    return {};
  }
  else if constexpr (refl::reflectable<U>) {
    if (wt != wire_type::length_delimited) [[unlikely]] {
      return cur.make_err(errc::wire_type_mismatch,
                          "expected length_delimited wire type for message");
    }
    const std::byte* p = cur.cur();
    const std::byte* err_pos = p;
    size_t len = 0;
    errc err{};
    if (!try_decode_length(p, cur.end(), len, err, err_pos)) [[unlikely]] {
      cur.restore(p);
      return make_error(err, static_cast<size_t>(err_pos - cur.begin()),
                        "invalid nested protobuf message length");
    }
    codec::binary_cursor sub(cur.begin(), p, p + len);
    cur.restore(p + len);
    return read_pb_message<ValidateUtf8>(sub, val, opts, depth + 1);
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported type in pb::reader");
    return cur.make_err(errc::unsupported_type, "unsupported protobuf type");
  }
}

template <typename T, size_t EntryIdx, bool ValidateUtf8 = false>
[[nodiscard]] IGUANA_FORCE_INLINE expected<void, error> invoke_pb_entry(
    T& msg, codec::binary_cursor& cur, wire_type wt, uint32_t field_no,
    const read_options& opts, uint32_t depth,
    size_t* arr_pos_base = nullptr) {
  using Meta = pb_meta<T>;
  constexpr pb_entry_desc desc = Meta::entries[EntryIdx];
  auto& field = refl::meta<T>::template get<desc.refl_index>(msg);
  using FT = std::remove_cvref_t<decltype(field)>;

  if constexpr (desc.is_variant) {
    using AltT = std::variant_alternative_t<desc.alt_index, FT>;
    if (field.index() != desc.alt_index) {
      field.template emplace<desc.alt_index>();
      if constexpr (contains_fixed_array<AltT>()) {
        arr_pos_base[EntryIdx] = 0;
      }
    }
    else if constexpr (!refl::reflectable<AltT>) {
      if constexpr (!contains_fixed_array<AltT>()) {
        field.template emplace<desc.alt_index>();
      }
    }
    auto& target = std::get<desc.alt_index>(field);
    if constexpr (contains_fixed_array<AltT>()) {
      return read_pb_fixed_array_wrapper<desc.mode, ValidateUtf8>(
          cur, wt, field_no, target, opts, depth, arr_pos_base[EntryIdx]);
    }
    else {
      return read_pb_field<desc.mode, ValidateUtf8>(cur, wt, field_no, target,
                                                    opts, depth);
    }
  }
  else if constexpr (contains_fixed_array<FT>()) {
    return read_pb_fixed_array_wrapper<desc.mode, ValidateUtf8>(
        cur, wt, field_no, field, opts, depth, arr_pos_base[EntryIdx]);
  }
  else {
    (void)arr_pos_base;
    return read_pb_field<desc.mode, ValidateUtf8>(cur, wt, field_no, field,
                                                  opts, depth);
  }
}

template <typename T, size_t EntryIdx, bool ValidateUtf8>
[[nodiscard]] expected<void, error> invoke_pb_entry_table(
    T& msg, codec::binary_cursor& cur, wire_type wt, uint32_t field_no,
    const read_options& opts, uint32_t depth, size_t* arr_pos_base) {
  return invoke_pb_entry<T, EntryIdx, ValidateUtf8>(msg, cur, wt, field_no,
                                                    opts, depth, arr_pos_base);
}

template <typename U, size_t Base, size_t Count, bool ValidateUtf8 = false>
[[nodiscard]] IGUANA_FORCE_INLINE expected<void, error> dispatch_pb_switch(
    size_t idx, U& msg, codec::binary_cursor& cur, wire_type wt, uint32_t fn,
    const read_options& opts, uint32_t depth, size_t* arr_pos_base = nullptr) {
  if constexpr (Count == 0) {
    (void)idx;
    (void)msg;
    (void)wt;
    (void)fn;
    (void)opts;
    (void)depth;
    (void)arr_pos_base;
    return cur.make_err(errc::invalid_field_number,
                        "invalid protobuf field dispatch index");
  }
  else if constexpr (Count <= 8) {
    switch (idx - Base) {
      case 0:
        return invoke_pb_entry<U, Base + 0, ValidateUtf8>(
            msg, cur, wt, fn, opts, depth, arr_pos_base);
      case 1:
        if constexpr (Count > 1) {
          return invoke_pb_entry<U, Base + 1, ValidateUtf8>(
              msg, cur, wt, fn, opts, depth, arr_pos_base);
        }
        break;
      case 2:
        if constexpr (Count > 2) {
          return invoke_pb_entry<U, Base + 2, ValidateUtf8>(
              msg, cur, wt, fn, opts, depth, arr_pos_base);
        }
        break;
      case 3:
        if constexpr (Count > 3) {
          return invoke_pb_entry<U, Base + 3, ValidateUtf8>(
              msg, cur, wt, fn, opts, depth, arr_pos_base);
        }
        break;
      case 4:
        if constexpr (Count > 4) {
          return invoke_pb_entry<U, Base + 4, ValidateUtf8>(
              msg, cur, wt, fn, opts, depth, arr_pos_base);
        }
        break;
      case 5:
        if constexpr (Count > 5) {
          return invoke_pb_entry<U, Base + 5, ValidateUtf8>(
              msg, cur, wt, fn, opts, depth, arr_pos_base);
        }
        break;
      case 6:
        if constexpr (Count > 6) {
          return invoke_pb_entry<U, Base + 6, ValidateUtf8>(
              msg, cur, wt, fn, opts, depth, arr_pos_base);
        }
        break;
      case 7:
        if constexpr (Count > 7) {
          return invoke_pb_entry<U, Base + 7, ValidateUtf8>(
              msg, cur, wt, fn, opts, depth, arr_pos_base);
        }
        break;
      default:
        break;
    }
    return cur.make_err(errc::invalid_field_number,
                        "invalid protobuf field dispatch index");
  }
  else {
    constexpr size_t Mid = Count / 2;
    if (idx < Base + Mid) {
      return dispatch_pb_switch<U, Base, Mid, ValidateUtf8>(
          idx, msg, cur, wt, fn, opts, depth, arr_pos_base);
    }
    return dispatch_pb_switch<U, Base + Mid, Count - Mid, ValidateUtf8>(
        idx, msg, cur, wt, fn, opts, depth, arr_pos_base);
  }
}

template <bool ValidateUtf8, typename T>
[[nodiscard]] expected<void, error> read_pb_message(codec::binary_cursor& cur,
                                                    T& msg,
                                                    const read_options& opts,
                                                    uint32_t depth) {
  if (depth > opts.max_depth) [[unlikely]] {
    return cur.make_err(errc::max_depth_exceeded,
                        "protobuf message nesting exceeds max_depth");
  }
  using U = std::remove_cvref_t<T>;
  using Meta = pb_meta<U>;

  struct empty_arr_pos {};
  [[maybe_unused]] std::conditional_t<
      Meta::has_fixed_array, std::array<size_t, Meta::wire_count>,
      empty_arr_pos>
      arr_pos{};

  size_t hint_idx = 0;
  const std::byte* p = cur.cur();
  const std::byte* const end = cur.end();
  while (p < end) {
    const std::byte* field_start = p;
    pb_tag tag{};
    errc tag_err{};
    const std::byte* err_pos = p;
    if (!try_decode_tag(p, end, tag, tag_err, err_pos)) [[unlikely]] {
      cur.restore(p);
      return make_error(tag_err, static_cast<size_t>(err_pos - cur.begin()),
                        "invalid protobuf tag");
    }
    cur.restore(p);
    const uint32_t fn = tag.field_number;
    const wire_type wt = tag.type;

    if constexpr (Meta::wire_count == 0) {
      auto sk = skip_unknown_field(cur, wt, fn, depth, opts.max_depth);
      if (!sk) return sk;
      if constexpr (Meta::has_unknown_fields) {
        auto& uf = refl::meta<U>::template get<*Meta::unknown_fields_index>(msg);
        uf.append(reinterpret_cast<const char*>(field_start),
                  static_cast<size_t>(cur.cur() - field_start));
      }
      p = cur.cur();
    }
    else {
      std::optional<size_t> found_idx;
      if (hint_idx < Meta::wire_count &&
          Meta::entries[hint_idx].field_number == fn) [[likely]] {
        found_idx = hint_idx;
      }
      else if (hint_idx > 0 &&
               Meta::entries[hint_idx - 1].field_number == fn) {
        found_idx = hint_idx - 1;
      }
      else {
        found_idx = Meta::tag_map.find(fn);
      }

      if (!found_idx) [[unlikely]] {
        auto sk = skip_unknown_field(cur, wt, fn, depth, opts.max_depth);
        if (!sk) return sk;
        if constexpr (Meta::has_unknown_fields) {
          auto& uf =
              refl::meta<U>::template get<*Meta::unknown_fields_index>(msg);
          uf.append(reinterpret_cast<const char*>(field_start),
                    static_cast<size_t>(cur.cur() - field_start));
        }
        p = cur.cur();
        continue;
      }

      hint_idx = *found_idx + 1;
      size_t* arr_ptr = nullptr;
      if constexpr (Meta::has_fixed_array) {
        arr_ptr = arr_pos.data();
      }
      if constexpr (Meta::wire_count <= 32) {
        auto res = dispatch_pb_switch<U, 0, Meta::wire_count, ValidateUtf8>(
            *found_idx, msg, cur, wt, fn, opts, depth, arr_ptr);
        if (!res) [[unlikely]] {
          return res;
        }
      }
      else {
        using handler_t = expected<void, error> (*)(
            U&, codec::binary_cursor&, wire_type, uint32_t, const read_options&,
            uint32_t, size_t*);
        constexpr auto dispatch_table =
            []<size_t... Is>(std::index_sequence<Is...>) {
              return std::array<handler_t, Meta::wire_count>{
                  &invoke_pb_entry_table<U, Is, ValidateUtf8>...};
            }(std::make_index_sequence<Meta::wire_count>{});

        auto res =
            dispatch_table[*found_idx](msg, cur, wt, fn, opts, depth, arr_ptr);
        if (!res) [[unlikely]] {
          return res;
        }
      }
      p = cur.cur();
    }
  }
  return {};
}

template <typename T>
[[nodiscard]] IGUANA_FORCE_INLINE expected<void, error> read_pb_root(
    T& value, std::string_view input, const read_options& opts) {
  using U = std::remove_cvref_t<T>;
  static_assert(refl::reflectable<U>,
                "Protobuf root type must be a reflectable message struct");
  if (input.size() > opts.max_message_size) [[unlikely]] {
    return make_error(errc::buffer_overflow, 0,
                      "protobuf input exceeds max_message_size");
  }
  codec::binary_cursor cur(input);
  if (opts.validate_utf8) [[unlikely]] {
    return read_pb_message<true>(cur, value, opts, 0);
  }
  return read_pb_message<false>(cur, value, opts, 0);
}

}  // namespace iguana::pb::detail
