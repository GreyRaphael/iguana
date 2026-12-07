#pragma once

#include <array>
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
inline constexpr size_t max_pb_message_size =
    static_cast<size_t>(std::numeric_limits<int32_t>::max());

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

[[nodiscard]] IGUANA_FORCE_INLINE constexpr size_t varint_size(
    uint64_t v) noexcept {
  if (v < 0x80u) [[likely]] {
    return 1;
  }
  const uint32_t bits = static_cast<uint32_t>(std::bit_width(v));
  return static_cast<size_t>((bits * 9u + 64u) >> 6u);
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

template <uint32_t Tag>
struct encoded_tag_bytes {
  static constexpr size_t size = varint_size(Tag);

  static consteval std::array<uint8_t, size> make_bytes() noexcept {
    std::array<uint8_t, size> arr{};
    uint32_t v = Tag;
    for (size_t i = 0; i + 1 < size; ++i) {
      arr[i] = static_cast<uint8_t>((v & 0x7Fu) | 0x80u);
      v >>= 7u;
    }
    arr[size - 1] = static_cast<uint8_t>(v);
    return arr;
  }

  static constexpr std::array<uint8_t, size> bytes = make_bytes();
};

IGUANA_FORCE_INLINE void encode_varint_raw(uint64_t v, uint8_t*& p) noexcept {
  if (v < 0x80u) [[likely]] {
    *p++ = static_cast<uint8_t>(v);
    return;
  }
  do {
    *p++ = static_cast<uint8_t>((v & 0x7Fu) | 0x80u);
    v >>= 7u;
  } while (v >= 0x80u);
  *p++ = static_cast<uint8_t>(v);
}

template <typename Buffer>
IGUANA_FORCE_INLINE void encode_varint(uint64_t v,
                                       codec::byte_sink<Buffer>& sink) {
  if (v < 0x80u) [[likely]] {
    sink.push_byte(static_cast<uint8_t>(v));
    return;
  }
  uint8_t buf[10];
  uint8_t* p = buf;
  encode_varint_raw(v, p);
  sink.append_bytes(buf, static_cast<size_t>(p - buf));
}

[[nodiscard]] IGUANA_FORCE_INLINE bool try_decode_varint(
    const std::byte*& p, const std::byte* end, uint64_t& out,
    errc& err) noexcept {
  if (p < end) [[likely]] {
    const uint8_t b0 = std::to_integer<uint8_t>(*p);
    if ((b0 & 0x80u) == 0) [[likely]] {
      ++p;
      out = b0;
      return true;
    }
  }
  else {
    err = errc::truncated_data;
    return false;
  }

  if (static_cast<size_t>(end - p) >= 10u) [[likely]] {
    uint64_t b = std::to_integer<uint8_t>(*p++);
    uint64_t res = b & 0x7Fu;
    b = std::to_integer<uint8_t>(*p++);
    res |= (b & 0x7Fu) << 7u;
    if ((b & 0x80u) == 0) [[likely]] {
      out = res;
      return true;
    }
    b = std::to_integer<uint8_t>(*p++);
    res |= (b & 0x7Fu) << 14u;
    if ((b & 0x80u) == 0) {
      out = res;
      return true;
    }
    b = std::to_integer<uint8_t>(*p++);
    res |= (b & 0x7Fu) << 21u;
    if ((b & 0x80u) == 0) {
      out = res;
      return true;
    }
    b = std::to_integer<uint8_t>(*p++);
    res |= (b & 0x7Fu) << 28u;
    if ((b & 0x80u) == 0) {
      out = res;
      return true;
    }
    b = std::to_integer<uint8_t>(*p++);
    res |= (b & 0x7Fu) << 35u;
    if ((b & 0x80u) == 0) {
      out = res;
      return true;
    }
    b = std::to_integer<uint8_t>(*p++);
    res |= (b & 0x7Fu) << 42u;
    if ((b & 0x80u) == 0) {
      out = res;
      return true;
    }
    b = std::to_integer<uint8_t>(*p++);
    res |= (b & 0x7Fu) << 49u;
    if ((b & 0x80u) == 0) {
      out = res;
      return true;
    }
    b = std::to_integer<uint8_t>(*p++);
    res |= (b & 0x7Fu) << 56u;
    if ((b & 0x80u) == 0) {
      out = res;
      return true;
    }
    b = std::to_integer<uint8_t>(*p++);
    if ((b & 0xFEu) != 0) {
      err = errc::varint_overflow;
      return false;
    }
    res |= (b & 0x01u) << 63u;
    out = res;
    return true;
  }

  uint64_t res = 0;
  for (size_t i = 0; i < 10u; ++i) {
    if (p >= end) {
      err = errc::truncated_data;
      return false;
    }
    const uint8_t byte = std::to_integer<uint8_t>(*p++);
    if (i == 9u && (byte & 0xFEu) != 0) {
      err = errc::varint_overflow;
      return false;
    }
    res |= static_cast<uint64_t>(byte & 0x7Fu) << (7u * i);
    if ((byte & 0x80u) == 0) {
      out = res;
      return true;
    }
  }
  err = errc::varint_overflow;
  return false;
}

[[nodiscard]] inline expected<uint64_t, error> decode_varint(
    codec::binary_cursor& cur) noexcept {
  const std::byte* p = cur.cur();
  uint64_t result = 0;
  errc err{};
  if (!try_decode_varint(p, cur.end(), result, err)) [[unlikely]] {
    cur.restore(p);
    return cur.make_err(
        err, err == errc::truncated_data
                 ? std::string_view("unexpected end of input while decoding varint")
                 : std::string_view("varint exceeds 64-bit limit"));
  }
  cur.restore(p);
  return result;
}

[[nodiscard]] IGUANA_FORCE_INLINE bool try_decode_length(
    const std::byte*& p, const std::byte* end, size_t& out_len, errc& err,
    const std::byte*& err_pos) noexcept {
  const std::byte* start = p;
  uint64_t len = 0;
  if (!try_decode_varint(p, end, len, err)) [[unlikely]] {
    err_pos = p;
    return false;
  }
  if (len > static_cast<size_t>(end - p)) [[unlikely]] {
    err = errc::truncated_data;
    err_pos = start;
    return false;
  }
  out_len = static_cast<size_t>(len);
  return true;
}

[[nodiscard]] inline expected<size_t, error> decode_length(
    codec::binary_cursor& cur) noexcept {
  const std::byte* p = cur.cur();
  const std::byte* err_pos = p;
  size_t len = 0;
  errc err{};
  if (!try_decode_length(p, cur.end(), len, err, err_pos)) [[unlikely]] {
    cur.restore(p);
    return make_error(
        err, static_cast<size_t>(err_pos - cur.begin()),
        err == errc::truncated_data
            ? std::string_view("length-delimited payload exceeds remaining bytes")
            : std::string_view("varint length overflow"));
  }
  cur.restore(p);
  return len;
}

struct pb_tag {
  uint32_t field_number{0};
  wire_type type{wire_type::varint};
};

[[nodiscard]] IGUANA_FORCE_INLINE bool try_decode_tag(
    const std::byte*& p, const std::byte* end, pb_tag& out, errc& err,
    const std::byte*& err_pos, bool allow_end_group = false) noexcept {
  const std::byte* start = p;
  uint64_t raw = 0;
  if (!try_decode_varint(p, end, raw, err)) [[unlikely]] {
    err_pos = p;
    return false;
  }
  if (raw == 0 || raw > std::numeric_limits<uint32_t>::max()) [[unlikely]] {
    err = errc::invalid_field_number;
    err_pos = start;
    return false;
  }
  const uint32_t u32 = static_cast<uint32_t>(raw);
  const uint8_t wt_raw = static_cast<uint8_t>(u32 & 0x7u);
  if (wt_raw > static_cast<uint8_t>(wire_type::fixed32)) [[unlikely]] {
    err = errc::invalid_wire_type;
    err_pos = start;
    return false;
  }
  const wire_type wt = static_cast<wire_type>(wt_raw);
  const uint32_t field_no = u32 >> 3u;
  if (field_no == 0 || field_no > max_field_number) [[unlikely]] {
    err = errc::invalid_field_number;
    err_pos = start;
    return false;
  }
  if (wt == wire_type::end_group && !allow_end_group) [[unlikely]] {
    err = errc::unmatched_group;
    err_pos = start;
    return false;
  }
  out.field_number = field_no;
  out.type = wt;
  return true;
}

[[nodiscard]] inline expected<pb_tag, error> decode_tag(
    codec::binary_cursor& cur, bool allow_end_group = false) noexcept {
  const std::byte* p = cur.cur();
  const std::byte* err_pos = p;
  pb_tag tag{};
  errc err{};
  if (!try_decode_tag(p, cur.end(), tag, err, err_pos, allow_end_group))
      [[unlikely]] {
    cur.restore(p);
    return make_error(err, static_cast<size_t>(err_pos - cur.begin()),
                      "invalid protobuf tag");
  }
  cur.restore(p);
  return tag;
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
