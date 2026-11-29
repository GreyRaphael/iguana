#pragma once

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

#include "iguana/codec/cursor.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"

namespace iguana::msgpack::detail {

template <typename Buffer>
IGUANA_FORCE_INLINE void write_nil(codec::byte_sink<Buffer>& sink) {
  sink.push_byte(0xC0u);
}

template <typename Buffer>
IGUANA_FORCE_INLINE void write_bool(codec::byte_sink<Buffer>& sink, bool v) {
  sink.push_byte(v ? 0xC3u : 0xC2u);
}

template <typename Buffer>
inline void write_uint(codec::byte_sink<Buffer>& sink, uint64_t v) {
  if (v <= 0x7Fu) {
    sink.push_byte(static_cast<uint8_t>(v));
  }
  else if (v <= 0xFFu) {
    sink.push_byte(0xCCu);
    sink.push_byte(static_cast<uint8_t>(v));
  }
  else if (v <= 0xFFFFu) {
    sink.push_byte(0xCDu);
    sink.write_be(static_cast<uint16_t>(v));
  }
  else if (v <= 0xFFFFFFFFu) {
    sink.push_byte(0xCEu);
    sink.write_be(static_cast<uint32_t>(v));
  }
  else {
    sink.push_byte(0xCFu);
    sink.write_be(v);
  }
}

template <typename Buffer>
inline void write_int(codec::byte_sink<Buffer>& sink, int64_t v) {
  if (v >= 0) {
    write_uint(sink, static_cast<uint64_t>(v));
  }
  else if (v >= -32) {
    sink.push_byte(static_cast<uint8_t>(static_cast<int8_t>(v)));
  }
  else if (v >= std::numeric_limits<int8_t>::min()) {
    sink.push_byte(0xD0u);
    sink.push_byte(static_cast<uint8_t>(static_cast<int8_t>(v)));
  }
  else if (v >= std::numeric_limits<int16_t>::min()) {
    sink.push_byte(0xD1u);
    sink.write_be(static_cast<int16_t>(v));
  }
  else if (v >= std::numeric_limits<int32_t>::min()) {
    sink.push_byte(0xD2u);
    sink.write_be(static_cast<int32_t>(v));
  }
  else {
    sink.push_byte(0xD3u);
    sink.write_be(v);
  }
}

template <typename Buffer>
IGUANA_FORCE_INLINE void write_float32(codec::byte_sink<Buffer>& sink,
                                       float v) {
  sink.push_byte(0xCAu);
  sink.write_be(std::bit_cast<uint32_t>(v));
}

template <typename Buffer>
IGUANA_FORCE_INLINE void write_float64(codec::byte_sink<Buffer>& sink,
                                       double v) {
  sink.push_byte(0xCBu);
  sink.write_be(std::bit_cast<uint64_t>(v));
}

template <typename Buffer>
[[nodiscard]] inline expected<void, error> write_str_header(
    codec::byte_sink<Buffer>& sink, size_t len) {
  if (len <= 31u) {
    sink.push_byte(static_cast<uint8_t>(0xA0u | len));
    return {};
  }
  if (len <= 0xFFu) {
    sink.push_byte(0xD9u);
    sink.push_byte(static_cast<uint8_t>(len));
    return {};
  }
  if (len <= 0xFFFFu) {
    sink.push_byte(0xDAu);
    sink.write_be(static_cast<uint16_t>(len));
    return {};
  }
  if (len <= 0xFFFFFFFFu) {
    sink.push_byte(0xDBu);
    sink.write_be(static_cast<uint32_t>(len));
    return {};
  }
  return make_error(errc::buffer_overflow, 0,
                    "string exceeds MessagePack 32-bit length");
}

template <typename Buffer>
[[nodiscard]] inline expected<void, error> write_bin_header(
    codec::byte_sink<Buffer>& sink, size_t len) {
  if (len <= 0xFFu) {
    sink.push_byte(0xC4u);
    sink.push_byte(static_cast<uint8_t>(len));
    return {};
  }
  if (len <= 0xFFFFu) {
    sink.push_byte(0xC5u);
    sink.write_be(static_cast<uint16_t>(len));
    return {};
  }
  if (len <= 0xFFFFFFFFu) {
    sink.push_byte(0xC6u);
    sink.write_be(static_cast<uint32_t>(len));
    return {};
  }
  return make_error(errc::buffer_overflow, 0,
                    "binary exceeds MessagePack 32-bit length");
}

template <typename Buffer>
[[nodiscard]] inline expected<void, error> write_array_header(
    codec::byte_sink<Buffer>& sink, size_t len) {
  if (len <= 15u) {
    sink.push_byte(static_cast<uint8_t>(0x90u | len));
    return {};
  }
  if (len <= 0xFFFFu) {
    sink.push_byte(0xDCu);
    sink.write_be(static_cast<uint16_t>(len));
    return {};
  }
  if (len <= 0xFFFFFFFFu) {
    sink.push_byte(0xDDu);
    sink.write_be(static_cast<uint32_t>(len));
    return {};
  }
  return make_error(errc::buffer_overflow, 0,
                    "array exceeds MessagePack 32-bit length");
}

template <typename Buffer>
[[nodiscard]] inline expected<void, error> write_map_header(
    codec::byte_sink<Buffer>& sink, size_t len) {
  if (len <= 15u) {
    sink.push_byte(static_cast<uint8_t>(0x80u | len));
    return {};
  }
  if (len <= 0xFFFFu) {
    sink.push_byte(0xDEu);
    sink.write_be(static_cast<uint16_t>(len));
    return {};
  }
  if (len <= 0xFFFFFFFFu) {
    sink.push_byte(0xDFu);
    sink.write_be(static_cast<uint32_t>(len));
    return {};
  }
  return make_error(errc::buffer_overflow, 0,
                    "map exceeds MessagePack 32-bit length");
}

struct decoded_int {
  bool is_signed{false};
  int64_t s{0};
  uint64_t u{0};
};

[[nodiscard]] inline expected<decoded_int, error> read_any_int(
    codec::binary_cursor& cur) noexcept {
  const size_t off = cur.offset();
  auto tag_res = cur.read_u8();
  if (!tag_res) return unexpected<error>(tag_res.error());
  const uint8_t b = *tag_res;

  if (b <= 0x7Fu) {
    return decoded_int{false, 0, b};
  }
  if (b >= 0xE0u) {
    return decoded_int{true, static_cast<int8_t>(b), 0};
  }
  switch (b) {
    case 0xC1u:
      return make_error(errc::invalid_msgpack_type, off,
                        "unused MessagePack format byte 0xC1");
    case 0xCCu: {
      auto v = cur.read_u8();
      if (!v) return unexpected<error>(v.error());
      return decoded_int{false, 0, *v};
    }
    case 0xCDu: {
      auto v = cur.read_be<uint16_t>();
      if (!v) return unexpected<error>(v.error());
      return decoded_int{false, 0, *v};
    }
    case 0xCEu: {
      auto v = cur.read_be<uint32_t>();
      if (!v) return unexpected<error>(v.error());
      return decoded_int{false, 0, *v};
    }
    case 0xCFu: {
      auto v = cur.read_be<uint64_t>();
      if (!v) return unexpected<error>(v.error());
      return decoded_int{false, 0, *v};
    }
    case 0xD0u: {
      auto v = cur.read_be<int8_t>();
      if (!v) return unexpected<error>(v.error());
      return decoded_int{true, *v, 0};
    }
    case 0xD1u: {
      auto v = cur.read_be<int16_t>();
      if (!v) return unexpected<error>(v.error());
      return decoded_int{true, *v, 0};
    }
    case 0xD2u: {
      auto v = cur.read_be<int32_t>();
      if (!v) return unexpected<error>(v.error());
      return decoded_int{true, *v, 0};
    }
    case 0xD3u: {
      auto v = cur.read_be<int64_t>();
      if (!v) return unexpected<error>(v.error());
      return decoded_int{true, *v, 0};
    }
    default:
      return make_error(errc::type_mismatch, off,
                        "expected MessagePack integer");
  }
}

template <typename IntT>
[[nodiscard]] inline expected<void, error> read_int_checked(
    codec::binary_cursor& cur, IntT& out) noexcept {
  const size_t off = cur.offset();
  auto r = read_any_int(cur);
  if (!r) return unexpected<error>(r.error());
  using U = std::remove_cvref_t<IntT>;

  if (r->is_signed && r->s < 0) {
    if constexpr (std::is_unsigned_v<U>) {
      return make_error(errc::number_out_of_range, off,
                        "negative integer for unsigned target");
    }
    else {
      if (r->s < static_cast<int64_t>(std::numeric_limits<U>::min())) {
        return make_error(errc::number_out_of_range, off,
                          "signed integer underflow");
      }
      out = static_cast<U>(r->s);
      return {};
    }
  }
  else {
    const uint64_t uv = r->is_signed ? static_cast<uint64_t>(r->s) : r->u;
    if (uv > static_cast<uint64_t>(std::numeric_limits<U>::max())) {
      return make_error(errc::number_out_of_range, off,
                        "integer value out of range");
    }
    out = static_cast<U>(uv);
    return {};
  }
}

template <typename FloatT>
[[nodiscard]] inline expected<void, error> read_float_value(
    codec::binary_cursor& cur, FloatT& out) noexcept {
  const size_t off = cur.offset();
  auto tag_res = cur.peek_u8();
  if (!tag_res) return unexpected<error>(tag_res.error());
  const uint8_t b = *tag_res;
  if (b == 0xC1u) {
    return make_error(errc::invalid_msgpack_type, off,
                      "unused MessagePack format byte 0xC1");
  }
  if (b == 0xCAu) {
    (void)cur.read_u8();
    auto raw = cur.read_be<uint32_t>();
    if (!raw) return unexpected<error>(raw.error());
    out = static_cast<FloatT>(std::bit_cast<float>(*raw));
    return {};
  }
  if (b == 0xCBu) {
    (void)cur.read_u8();
    auto raw = cur.read_be<uint64_t>();
    if (!raw) return unexpected<error>(raw.error());
    out = static_cast<FloatT>(std::bit_cast<double>(*raw));
    return {};
  }
  auto iv = read_any_int(cur);
  if (!iv) {
    return make_error(errc::type_mismatch, off,
                      "expected MessagePack float or number");
  }
  out = iv->is_signed ? static_cast<FloatT>(iv->s)
                      : static_cast<FloatT>(iv->u);
  return {};
}

[[nodiscard]] inline expected<size_t, error> read_str_len(
    codec::binary_cursor& cur) noexcept {
  const size_t off = cur.offset();
  auto b_res = cur.read_u8();
  if (!b_res) return unexpected<error>(b_res.error());
  const uint8_t b = *b_res;
  if ((b & 0xE0u) == 0xA0u) {
    return static_cast<size_t>(b & 0x1Fu);
  }
  if (b == 0xD9u) {
    auto n = cur.read_u8();
    if (!n) return unexpected<error>(n.error());
    return static_cast<size_t>(*n);
  }
  if (b == 0xDAu) {
    auto n = cur.read_be<uint16_t>();
    if (!n) return unexpected<error>(n.error());
    return static_cast<size_t>(*n);
  }
  if (b == 0xDBu) {
    auto n = cur.read_be<uint32_t>();
    if (!n) return unexpected<error>(n.error());
    return static_cast<size_t>(*n);
  }
  if (b == 0xC1u) {
    return make_error(errc::invalid_msgpack_type, off,
                      "unused MessagePack format byte 0xC1");
  }
  return make_error(errc::type_mismatch, off, "expected MessagePack string");
}

[[nodiscard]] inline expected<size_t, error> read_bin_len(
    codec::binary_cursor& cur) noexcept {
  const size_t off = cur.offset();
  auto b_res = cur.read_u8();
  if (!b_res) return unexpected<error>(b_res.error());
  const uint8_t b = *b_res;
  if (b == 0xC4u) {
    auto n = cur.read_u8();
    if (!n) return unexpected<error>(n.error());
    return static_cast<size_t>(*n);
  }
  if (b == 0xC5u) {
    auto n = cur.read_be<uint16_t>();
    if (!n) return unexpected<error>(n.error());
    return static_cast<size_t>(*n);
  }
  if (b == 0xC6u) {
    auto n = cur.read_be<uint32_t>();
    if (!n) return unexpected<error>(n.error());
    return static_cast<size_t>(*n);
  }
  if (b == 0xC1u) {
    return make_error(errc::invalid_msgpack_type, off,
                      "unused MessagePack format byte 0xC1");
  }
  return make_error(errc::type_mismatch, off, "expected MessagePack binary");
}

[[nodiscard]] inline expected<size_t, error> read_array_len(
    codec::binary_cursor& cur) noexcept {
  const size_t off = cur.offset();
  auto b_res = cur.read_u8();
  if (!b_res) return unexpected<error>(b_res.error());
  const uint8_t b = *b_res;
  size_t len = 0;
  if ((b & 0xF0u) == 0x90u) {
    len = static_cast<size_t>(b & 0x0Fu);
  }
  else if (b == 0xDCu) {
    auto n = cur.read_be<uint16_t>();
    if (!n) return unexpected<error>(n.error());
    len = static_cast<size_t>(*n);
  }
  else if (b == 0xDDu) {
    auto n = cur.read_be<uint32_t>();
    if (!n) return unexpected<error>(n.error());
    len = static_cast<size_t>(*n);
  }
  else if (b == 0xC1u) {
    return make_error(errc::invalid_msgpack_type, off,
                      "unused MessagePack format byte 0xC1");
  }
  else {
    return make_error(errc::type_mismatch, off, "expected MessagePack array");
  }
  if (len > cur.remaining()) {
    return make_error(errc::truncated_data, off,
                      "MessagePack array length exceeds remaining bytes");
  }
  return len;
}

[[nodiscard]] inline expected<size_t, error> read_map_len(
    codec::binary_cursor& cur) noexcept {
  const size_t off = cur.offset();
  auto b_res = cur.read_u8();
  if (!b_res) return unexpected<error>(b_res.error());
  const uint8_t b = *b_res;
  size_t len = 0;
  if ((b & 0xF0u) == 0x80u) {
    len = static_cast<size_t>(b & 0x0Fu);
  }
  else if (b == 0xDEu) {
    auto n = cur.read_be<uint16_t>();
    if (!n) return unexpected<error>(n.error());
    len = static_cast<size_t>(*n);
  }
  else if (b == 0xDFu) {
    auto n = cur.read_be<uint32_t>();
    if (!n) return unexpected<error>(n.error());
    len = static_cast<size_t>(*n);
  }
  else if (b == 0xC1u) {
    return make_error(errc::invalid_msgpack_type, off,
                      "unused MessagePack format byte 0xC1");
  }
  else {
    return make_error(errc::type_mismatch, off, "expected MessagePack map");
  }
  if (len > cur.remaining() / 2u) {
    return make_error(errc::truncated_data, off,
                      "MessagePack map length exceeds remaining bytes");
  }
  return len;
}

[[nodiscard]] inline expected<void, error> skip_value(
    codec::binary_cursor& cur, uint32_t depth, uint32_t max_depth) noexcept {
  if (depth > max_depth) {
    return cur.make_err(errc::max_depth_exceeded,
                        "MessagePack nesting exceeds max_depth");
  }
  const size_t off = cur.offset();
  auto b_res = cur.read_u8();
  if (!b_res) return unexpected<error>(b_res.error());
  const uint8_t b = *b_res;

  if (b <= 0x7Fu || b >= 0xE0u) {
    return {};
  }
  if ((b & 0xE0u) == 0xA0u) {
    return cur.skip(static_cast<size_t>(b & 0x1Fu));
  }
  if ((b & 0xF0u) == 0x90u) {
    const size_t len = static_cast<size_t>(b & 0x0Fu);
    if (len > cur.remaining()) {
      return make_error(errc::truncated_data, off,
                        "MessagePack array exceeds remaining bytes");
    }
    for (size_t i = 0; i < len; ++i) {
      if (auto r = skip_value(cur, depth + 1, max_depth); !r) return r;
    }
    return {};
  }
  if ((b & 0xF0u) == 0x80u) {
    const size_t len = static_cast<size_t>(b & 0x0Fu);
    if (len > cur.remaining() / 2u) {
      return make_error(errc::truncated_data, off,
                        "MessagePack map exceeds remaining bytes");
    }
    for (size_t i = 0; i < len; ++i) {
      if (auto r = skip_value(cur, depth + 1, max_depth); !r) return r;
      if (auto r = skip_value(cur, depth + 1, max_depth); !r) return r;
    }
    return {};
  }

  switch (b) {
    case 0xC0u:
    case 0xC2u:
    case 0xC3u:
      return {};
    case 0xC1u:
      return make_error(errc::invalid_msgpack_type, off,
                        "unused MessagePack format byte 0xC1");
    case 0xC4u:
    case 0xD9u: {
      auto n = cur.read_u8();
      if (!n) return unexpected<error>(n.error());
      return cur.skip(*n);
    }
    case 0xC5u:
    case 0xDAu: {
      auto n = cur.read_be<uint16_t>();
      if (!n) return unexpected<error>(n.error());
      return cur.skip(*n);
    }
    case 0xC6u:
    case 0xDBu: {
      auto n = cur.read_be<uint32_t>();
      if (!n) return unexpected<error>(n.error());
      return cur.skip(*n);
    }
    case 0xC7u: {
      auto n = cur.read_u8();
      if (!n) return unexpected<error>(n.error());
      return cur.skip(1u + static_cast<size_t>(*n));  // type byte + data
    }
    case 0xC8u: {
      auto n = cur.read_be<uint16_t>();
      if (!n) return unexpected<error>(n.error());
      return cur.skip(1u + static_cast<size_t>(*n));
    }
    case 0xC9u: {
      auto n = cur.read_be<uint32_t>();
      if (!n) return unexpected<error>(n.error());
      return cur.skip(1u + static_cast<size_t>(*n));
    }
    case 0xCAu:
    case 0xCEu:
    case 0xD2u:
      return cur.skip(4);
    case 0xCBu:
    case 0xCFu:
    case 0xD3u:
      return cur.skip(8);
    case 0xCCu:
    case 0xD0u:
      return cur.skip(1);
    case 0xCDu:
    case 0xD1u:
    case 0xD4u:  // fixext 1: 1 type + 1 data
      return cur.skip(2);
    case 0xD5u:  // fixext 2: 1 type + 2 data
      return cur.skip(3);
    case 0xD6u:  // fixext 4: 1 type + 4 data
      return cur.skip(5);
    case 0xD7u:  // fixext 8: 1 type + 8 data
      return cur.skip(9);
    case 0xD8u:  // fixext 16: 1 type + 16 data
      return cur.skip(17);
    case 0xDCu: {
      auto n = cur.read_be<uint16_t>();
      if (!n) return unexpected<error>(n.error());
      if (*n > cur.remaining()) {
        return make_error(errc::truncated_data, off,
                          "MessagePack array exceeds remaining bytes");
      }
      for (size_t i = 0; i < *n; ++i) {
        if (auto r = skip_value(cur, depth + 1, max_depth); !r) return r;
      }
      return {};
    }
    case 0xDDu: {
      auto n = cur.read_be<uint32_t>();
      if (!n) return unexpected<error>(n.error());
      if (*n > cur.remaining()) {
        return make_error(errc::truncated_data, off,
                          "MessagePack array exceeds remaining bytes");
      }
      for (size_t i = 0; i < *n; ++i) {
        if (auto r = skip_value(cur, depth + 1, max_depth); !r) return r;
      }
      return {};
    }
    case 0xDEu: {
      auto n = cur.read_be<uint16_t>();
      if (!n) return unexpected<error>(n.error());
      if (*n > cur.remaining() / 2u) {
        return make_error(errc::truncated_data, off,
                          "MessagePack map exceeds remaining bytes");
      }
      for (size_t i = 0; i < *n; ++i) {
        if (auto r = skip_value(cur, depth + 1, max_depth); !r) return r;
        if (auto r = skip_value(cur, depth + 1, max_depth); !r) return r;
      }
      return {};
    }
    case 0xDFu: {
      auto n = cur.read_be<uint32_t>();
      if (!n) return unexpected<error>(n.error());
      if (*n > cur.remaining() / 2u) {
        return make_error(errc::truncated_data, off,
                          "MessagePack map exceeds remaining bytes");
      }
      for (size_t i = 0; i < *n; ++i) {
        if (auto r = skip_value(cur, depth + 1, max_depth); !r) return r;
        if (auto r = skip_value(cur, depth + 1, max_depth); !r) return r;
      }
      return {};
    }
    default:
      return make_error(errc::invalid_msgpack_type, off,
                        "unhandled MessagePack byte");
  }
}

}  // namespace iguana::msgpack::detail
