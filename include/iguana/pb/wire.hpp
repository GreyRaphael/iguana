#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

#include "iguana/codec/cursor.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"

namespace iguana::pb {

enum class wire_type : uint8_t {
  varint = 0,
  fixed64 = 1,
  length_delimited = 2,
  start_group = 3,
  end_group = 4,
  fixed32 = 5,
};

inline constexpr uint32_t max_field_number = (uint32_t{1} << 29) - 1;

[[nodiscard]] constexpr bool is_valid_field_number(uint32_t field_no) noexcept {
  return field_no >= 1 && field_no <= max_field_number &&
         (field_no < 19000 || field_no > 19999);
}

namespace detail {

template <typename T>
[[nodiscard]] constexpr uint64_t to_varint_u64(T val) noexcept {
  if constexpr (std::is_signed_v<T>) {
    return static_cast<uint64_t>(static_cast<int64_t>(val));
  }
  else {
    return static_cast<uint64_t>(val);
  }
}

[[nodiscard]] constexpr size_t varint_size(uint64_t v) noexcept {
  const uint32_t bits = static_cast<uint32_t>(std::bit_width(v | 1ULL));
  return static_cast<size_t>((bits + 6u) / 7u);
}

[[nodiscard]] constexpr uint32_t encode_zigzag32(int32_t v) noexcept {
  const uint32_t uv = static_cast<uint32_t>(v);
  return (uv << 1u) ^ static_cast<uint32_t>(-static_cast<int32_t>(uv >> 31u));
}

[[nodiscard]] constexpr uint64_t encode_zigzag64(int64_t v) noexcept {
  const uint64_t uv = static_cast<uint64_t>(v);
  return (uv << 1u) ^ static_cast<uint64_t>(-static_cast<int64_t>(uv >> 63u));
}

[[nodiscard]] constexpr int32_t decode_zigzag32(uint32_t u) noexcept {
  return static_cast<int32_t>((u >> 1u) ^
                              static_cast<uint32_t>(-static_cast<int32_t>(u & 1u)));
}

[[nodiscard]] constexpr int64_t decode_zigzag64(uint64_t u) noexcept {
  return static_cast<int64_t>((u >> 1u) ^
                              static_cast<uint64_t>(-static_cast<int64_t>(u & 1u)));
}

[[nodiscard]] constexpr uint32_t make_tag(uint32_t field_no,
                                          wire_type wt) noexcept {
  return (field_no << 3u) | static_cast<uint32_t>(wt);
}

template <typename Buffer>
IGUANA_FORCE_INLINE void encode_varint(uint64_t v,
                                       codec::byte_sink<Buffer>& sink) {
  uint8_t buf[10];
  size_t i = 0;
  while (v >= 0x80u) {
    buf[i++] = static_cast<uint8_t>((v & 0x7Fu) | 0x80u);
    v >>= 7u;
  }
  buf[i++] = static_cast<uint8_t>(v);
  sink.append_bytes(buf, i);
}

[[nodiscard]] inline expected<uint64_t, error> decode_varint(
    codec::binary_cursor& cur) noexcept {
  if (cur.eof()) {
    return cur.make_err(errc::truncated_data,
                        "unexpected end of input while decoding varint");
  }
  uint64_t result = 0;
  for (size_t i = 0; i < 10; ++i) {
    auto b_res = cur.read_u8();
    if (!b_res) {
      return unexpected<error>(b_res.error());
    }
    const uint8_t byte = *b_res;
    if (i == 9 && (byte & 0xFEu) != 0) {
      return cur.make_err(errc::varint_overflow,
                          "varint exceeds 64-bit limit");
    }
    result |= static_cast<uint64_t>(byte & 0x7Fu) << (7u * i);
    if ((byte & 0x80u) == 0) {
      return result;
    }
  }
  return cur.make_err(errc::varint_overflow, "varint exceeds 10 bytes");
}

[[nodiscard]] inline expected<size_t, error> decode_length(
    codec::binary_cursor& cur) noexcept {
  const size_t start_off = cur.offset();
  auto len_res = decode_varint(cur);
  if (!len_res) {
    return unexpected<error>(len_res.error());
  }
  if (*len_res > cur.remaining()) {
    return make_error(errc::truncated_data, start_off,
                      "length-delimited payload exceeds remaining bytes");
  }
  return static_cast<size_t>(*len_res);
}

struct pb_tag {
  uint32_t field_number{0};
  wire_type type{wire_type::varint};
};

[[nodiscard]] inline expected<pb_tag, error> decode_tag(
    codec::binary_cursor& cur, bool allow_end_group = false) noexcept {
  const size_t start_off = cur.offset();
  auto raw_res = decode_varint(cur);
  if (!raw_res) {
    return unexpected<error>(raw_res.error());
  }
  const uint64_t raw = *raw_res;
  if (raw == 0 || raw > std::numeric_limits<uint32_t>::max()) {
    return make_error(errc::invalid_field_number, start_off,
                      "protobuf tag out of 32-bit range");
  }
  const uint32_t u32 = static_cast<uint32_t>(raw);
  const uint8_t wt_raw = static_cast<uint8_t>(u32 & 0x7u);
  if (wt_raw > static_cast<uint8_t>(wire_type::fixed32)) {
    return make_error(errc::invalid_wire_type, start_off,
                      "invalid protobuf wire type");
  }
  const wire_type wt = static_cast<wire_type>(wt_raw);
  const uint32_t field_no = u32 >> 3u;
  if (field_no == 0 || field_no > max_field_number) {
    return make_error(errc::invalid_field_number, start_off,
                      "invalid protobuf field number 0");
  }
  if (wt == wire_type::end_group && !allow_end_group) {
    return make_error(errc::unmatched_group, start_off,
                      "unexpected protobuf end_group tag");
  }
  return pb_tag{field_no, wt};
}

[[nodiscard]] inline expected<void, error> skip_unknown_field(
    codec::binary_cursor& cur, wire_type wt, uint32_t field_no, uint32_t depth,
    uint32_t max_depth) noexcept {
  if (depth > max_depth) {
    return cur.make_err(errc::max_depth_exceeded,
                        "protobuf unknown group nesting too deep");
  }
  switch (wt) {
    case wire_type::varint: {
      auto v = decode_varint(cur);
      if (!v) {
        return unexpected<error>(v.error());
      }
      return {};
    }
    case wire_type::fixed64:
      return cur.skip(8);
    case wire_type::fixed32:
      return cur.skip(4);
    case wire_type::length_delimited: {
      auto len_res = decode_length(cur);
      if (!len_res) {
        return unexpected<error>(len_res.error());
      }
      return cur.skip(*len_res);
    }
    case wire_type::start_group: {
      while (!cur.eof()) {
        auto tag_res = decode_tag(cur, true);
        if (!tag_res) {
          return unexpected<error>(tag_res.error());
        }
        if (tag_res->type == wire_type::end_group) {
          if (tag_res->field_number != field_no) {
            return cur.make_err(errc::unmatched_group,
                                "mismatched protobuf end_group tag");
          }
          return {};
        }
        auto sk = skip_unknown_field(cur, tag_res->type, tag_res->field_number,
                                     depth + 1, max_depth);
        if (!sk) {
          return sk;
        }
      }
      return cur.make_err(errc::unmatched_group,
                          "unterminated protobuf start_group");
    }
    case wire_type::end_group:
      return cur.make_err(errc::unmatched_group,
                          "unexpected protobuf end_group");
  }
  return cur.make_err(errc::invalid_wire_type, "invalid protobuf wire type");
}

}  // namespace detail

}  // namespace iguana::pb
