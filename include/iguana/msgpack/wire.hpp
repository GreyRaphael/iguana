#pragma once

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string_view>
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

template <typename T>
[[nodiscard]] IGUANA_FORCE_INLINE bool try_read_be(const std::byte*& p,
                                                   const std::byte* end,
                                                   T& out) noexcept {
  if (static_cast<size_t>(end - p) < sizeof(T)) [[unlikely]] {
    return false;
  }
  T val{};
  std::memcpy(&val, p, sizeof(T));
  p += sizeof(T);
  out = iguana::detail::from_big_endian(val);
  return true;
}

[[nodiscard]] IGUANA_FORCE_INLINE bool try_read_any_int(
    const std::byte*& p, const std::byte* end, decoded_int& out, errc& err,
    const std::byte*& err_pos, std::string_view& err_msg) noexcept {
  if (p >= end) [[unlikely]] {
    err = errc::truncated_data;
    err_pos = p;
    err_msg = "unexpected end of binary input";
    return false;
  }
  const std::byte* start = p;
  const uint8_t b = std::to_integer<uint8_t>(*p++);

  if (b <= 0x7Fu) [[likely]] {
    out = decoded_int{false, 0, b};
    return true;
  }
  if (b >= 0xE0u) {
    out = decoded_int{true, static_cast<int8_t>(b), 0};
    return true;
  }
  switch (b) {
    case 0xC1u:
      err = errc::invalid_msgpack_type;
      err_pos = start;
      err_msg = "unused MessagePack format byte 0xC1";
      return false;
    case 0xCCu: {
      if (p >= end) [[unlikely]] {
        err = errc::truncated_data;
        err_pos = p;
        err_msg = "unexpected end of binary input";
        return false;
      }
      out = decoded_int{false, 0, std::to_integer<uint8_t>(*p++)};
      return true;
    }
    case 0xCDu: {
      uint16_t v = 0;
      if (!try_read_be(p, end, v)) [[unlikely]] {
        err = errc::truncated_data;
        err_pos = p;
        err_msg = "truncated big-endian value";
        return false;
      }
      out = decoded_int{false, 0, v};
      return true;
    }
    case 0xCEu: {
      uint32_t v = 0;
      if (!try_read_be(p, end, v)) [[unlikely]] {
        err = errc::truncated_data;
        err_pos = p;
        err_msg = "truncated big-endian value";
        return false;
      }
      out = decoded_int{false, 0, v};
      return true;
    }
    case 0xCFu: {
      uint64_t v = 0;
      if (!try_read_be(p, end, v)) [[unlikely]] {
        err = errc::truncated_data;
        err_pos = p;
        err_msg = "truncated big-endian value";
        return false;
      }
      out = decoded_int{false, 0, v};
      return true;
    }
    case 0xD0u: {
      if (p >= end) [[unlikely]] {
        err = errc::truncated_data;
        err_pos = p;
        err_msg = "unexpected end of binary input";
        return false;
      }
      out = decoded_int{true, static_cast<int8_t>(std::to_integer<uint8_t>(*p++)),
                        0};
      return true;
    }
    case 0xD1u: {
      int16_t v = 0;
      if (!try_read_be(p, end, v)) [[unlikely]] {
        err = errc::truncated_data;
        err_pos = p;
        err_msg = "truncated big-endian value";
        return false;
      }
      out = decoded_int{true, v, 0};
      return true;
    }
    case 0xD2u: {
      int32_t v = 0;
      if (!try_read_be(p, end, v)) [[unlikely]] {
        err = errc::truncated_data;
        err_pos = p;
        err_msg = "truncated big-endian value";
        return false;
      }
      out = decoded_int{true, v, 0};
      return true;
    }
    case 0xD3u: {
      int64_t v = 0;
      if (!try_read_be(p, end, v)) [[unlikely]] {
        err = errc::truncated_data;
        err_pos = p;
        err_msg = "truncated big-endian value";
        return false;
      }
      out = decoded_int{true, v, 0};
      return true;
    }
    default:
      err = errc::type_mismatch;
      err_pos = start;
      err_msg = "expected MessagePack integer";
      return false;
  }
}

[[nodiscard]] inline expected<decoded_int, error> read_any_int(
    codec::binary_cursor& cur) noexcept {
  const std::byte* p = cur.cur();
  const std::byte* err_pos = p;
  decoded_int out{};
  errc err{};
  std::string_view msg{};
  if (!try_read_any_int(p, cur.end(), out, err, err_pos, msg)) [[unlikely]] {
    cur.restore(p);
    return make_error(err, static_cast<size_t>(err_pos - cur.begin()), msg);
  }
  cur.restore(p);
  return out;
}

template <typename IntT>
[[nodiscard]] inline expected<void, error> read_int_checked(
    codec::binary_cursor& cur, IntT& out) noexcept {
  const std::byte* p = cur.cur();
  const std::byte* start = p;
  const std::byte* err_pos = p;
  decoded_int r{};
  errc err{};
  std::string_view msg{};
  if (!try_read_any_int(p, cur.end(), r, err, err_pos, msg)) [[unlikely]] {
    cur.restore(p);
    return make_error(err, static_cast<size_t>(err_pos - cur.begin()), msg);
  }
  cur.restore(p);
  using U = std::remove_cvref_t<IntT>;

  if (r.is_signed && r.s < 0) {
    if constexpr (std::is_unsigned_v<U>) {
      return make_error(errc::number_out_of_range,
                        static_cast<size_t>(start - cur.begin()),
                        "negative integer for unsigned target");
    }
    else {
      if (r.s < static_cast<int64_t>(std::numeric_limits<U>::min())) {
        return make_error(errc::number_out_of_range,
                          static_cast<size_t>(start - cur.begin()),
                          "signed integer underflow");
      }
      out = static_cast<U>(r.s);
      return {};
    }
  }
  else {
    const uint64_t uv = r.is_signed ? static_cast<uint64_t>(r.s) : r.u;
    if (uv > static_cast<uint64_t>(std::numeric_limits<U>::max())) {
      return make_error(errc::number_out_of_range,
                        static_cast<size_t>(start - cur.begin()),
                        "integer value out of range");
    }
    out = static_cast<U>(uv);
    return {};
  }
}

template <typename FloatT>
[[nodiscard]] inline expected<void, error> read_float_value(
    codec::binary_cursor& cur, FloatT& out) noexcept {
  const std::byte* p = cur.cur();
  const std::byte* const end = cur.end();
  if (p >= end) [[unlikely]] {
    return cur.make_err(errc::truncated_data, "unexpected end of binary input");
  }
  const std::byte* start = p;
  const uint8_t b = std::to_integer<uint8_t>(*p);
  if (b == 0xC1u) [[unlikely]] {
    return make_error(errc::invalid_msgpack_type,
                      static_cast<size_t>(start - cur.begin()),
                      "unused MessagePack format byte 0xC1");
  }
  if (b == 0xCAu) {
    ++p;
    uint32_t raw = 0;
    if (!try_read_be(p, end, raw)) [[unlikely]] {
      cur.restore(p);
      return cur.make_err(errc::truncated_data, "truncated big-endian value");
    }
    cur.restore(p);
    out = static_cast<FloatT>(std::bit_cast<float>(raw));
    return {};
  }
  if (b == 0xCBu) {
    ++p;
    uint64_t raw = 0;
    if (!try_read_be(p, end, raw)) [[unlikely]] {
      cur.restore(p);
      return cur.make_err(errc::truncated_data, "truncated big-endian value");
    }
    cur.restore(p);
    out = static_cast<FloatT>(std::bit_cast<double>(raw));
    return {};
  }
  decoded_int iv{};
  errc err{};
  const std::byte* err_pos = p;
  std::string_view msg{};
  if (!try_read_any_int(p, end, iv, err, err_pos, msg)) [[unlikely]] {
    cur.restore(p);
    return make_error(errc::type_mismatch,
                      static_cast<size_t>(start - cur.begin()),
                      "expected MessagePack float or number");
  }
  cur.restore(p);
  out = iv.is_signed ? static_cast<FloatT>(iv.s) : static_cast<FloatT>(iv.u);
  return {};
}

[[nodiscard]] IGUANA_FORCE_INLINE bool try_read_str_len(
    const std::byte*& p, const std::byte* end, size_t& out_len, errc& err,
    const std::byte*& err_pos, std::string_view& err_msg) noexcept {
  if (p >= end) [[unlikely]] {
    err = errc::truncated_data;
    err_pos = p;
    err_msg = "unexpected end of binary input";
    return false;
  }
  const std::byte* start = p;
  const uint8_t b = std::to_integer<uint8_t>(*p++);
  if ((b & 0xE0u) == 0xA0u) [[likely]] {
    out_len = static_cast<size_t>(b & 0x1Fu);
    return true;
  }
  if (b == 0xD9u) {
    if (p >= end) [[unlikely]] {
      err = errc::truncated_data;
      err_pos = p;
      err_msg = "unexpected end of binary input";
      return false;
    }
    out_len = static_cast<size_t>(std::to_integer<uint8_t>(*p++));
    return true;
  }
  if (b == 0xDAu) {
    uint16_t n = 0;
    if (!try_read_be(p, end, n)) [[unlikely]] {
      err = errc::truncated_data;
      err_pos = p;
      err_msg = "truncated big-endian value";
      return false;
    }
    out_len = static_cast<size_t>(n);
    return true;
  }
  if (b == 0xDBu) {
    uint32_t n = 0;
    if (!try_read_be(p, end, n)) [[unlikely]] {
      err = errc::truncated_data;
      err_pos = p;
      err_msg = "truncated big-endian value";
      return false;
    }
    out_len = static_cast<size_t>(n);
    return true;
  }
  if (b == 0xC1u) {
    err = errc::invalid_msgpack_type;
    err_pos = start;
    err_msg = "unused MessagePack format byte 0xC1";
    return false;
  }
  err = errc::type_mismatch;
  err_pos = start;
  err_msg = "expected MessagePack string";
  return false;
}

[[nodiscard]] inline expected<size_t, error> read_str_len(
    codec::binary_cursor& cur) noexcept {
  const std::byte* p = cur.cur();
  const std::byte* err_pos = p;
  size_t len = 0;
  errc err{};
  std::string_view msg{};
  if (!try_read_str_len(p, cur.end(), len, err, err_pos, msg)) [[unlikely]] {
    cur.restore(p);
    return make_error(err, static_cast<size_t>(err_pos - cur.begin()), msg);
  }
  cur.restore(p);
  return len;
}

[[nodiscard]] inline expected<size_t, error> read_bin_len(
    codec::binary_cursor& cur) noexcept {
  const std::byte* p = cur.cur();
  const std::byte* const end = cur.end();
  if (p >= end) [[unlikely]] {
    return cur.make_err(errc::truncated_data, "unexpected end of binary input");
  }
  const std::byte* start = p;
  const uint8_t b = std::to_integer<uint8_t>(*p++);
  if (b == 0xC4u) {
    if (p >= end) [[unlikely]] {
      cur.restore(p);
      return cur.make_err(errc::truncated_data,
                          "unexpected end of binary input");
    }
    const size_t n = static_cast<size_t>(std::to_integer<uint8_t>(*p++));
    cur.restore(p);
    return n;
  }
  if (b == 0xC5u) {
    uint16_t n = 0;
    if (!try_read_be(p, end, n)) [[unlikely]] {
      cur.restore(p);
      return cur.make_err(errc::truncated_data, "truncated big-endian value");
    }
    cur.restore(p);
    return static_cast<size_t>(n);
  }
  if (b == 0xC6u) {
    uint32_t n = 0;
    if (!try_read_be(p, end, n)) [[unlikely]] {
      cur.restore(p);
      return cur.make_err(errc::truncated_data, "truncated big-endian value");
    }
    cur.restore(p);
    return static_cast<size_t>(n);
  }
  cur.restore(p);
  if (b == 0xC1u) {
    return make_error(errc::invalid_msgpack_type,
                      static_cast<size_t>(start - cur.begin()),
                      "unused MessagePack format byte 0xC1");
  }
  return make_error(errc::type_mismatch,
                    static_cast<size_t>(start - cur.begin()),
                    "expected MessagePack binary");
}

[[nodiscard]] inline expected<size_t, error> read_array_len(
    codec::binary_cursor& cur) noexcept {
  const std::byte* p = cur.cur();
  const std::byte* const end = cur.end();
  if (p >= end) [[unlikely]] {
    return cur.make_err(errc::truncated_data, "unexpected end of binary input");
  }
  const std::byte* start = p;
  const uint8_t b = std::to_integer<uint8_t>(*p++);
  size_t len = 0;
  if ((b & 0xF0u) == 0x90u) [[likely]] {
    len = static_cast<size_t>(b & 0x0Fu);
  }
  else if (b == 0xDCu) {
    uint16_t n = 0;
    if (!try_read_be(p, end, n)) [[unlikely]] {
      cur.restore(p);
      return cur.make_err(errc::truncated_data, "truncated big-endian value");
    }
    len = static_cast<size_t>(n);
  }
  else if (b == 0xDDu) {
    uint32_t n = 0;
    if (!try_read_be(p, end, n)) [[unlikely]] {
      cur.restore(p);
      return cur.make_err(errc::truncated_data, "truncated big-endian value");
    }
    len = static_cast<size_t>(n);
  }
  else if (b == 0xC1u) {
    cur.restore(p);
    return make_error(errc::invalid_msgpack_type,
                      static_cast<size_t>(start - cur.begin()),
                      "unused MessagePack format byte 0xC1");
  }
  else {
    cur.restore(p);
    return make_error(errc::type_mismatch,
                      static_cast<size_t>(start - cur.begin()),
                      "expected MessagePack array");
  }
  cur.restore(p);
  if (len > static_cast<size_t>(end - p)) [[unlikely]] {
    return make_error(errc::truncated_data,
                      static_cast<size_t>(start - cur.begin()),
                      "MessagePack array length exceeds remaining bytes");
  }
  return len;
}

[[nodiscard]] inline expected<size_t, error> read_map_len(
    codec::binary_cursor& cur) noexcept {
  const std::byte* p = cur.cur();
  const std::byte* const end = cur.end();
  if (p >= end) [[unlikely]] {
    return cur.make_err(errc::truncated_data, "unexpected end of binary input");
  }
  const std::byte* start = p;
  const uint8_t b = std::to_integer<uint8_t>(*p++);
  size_t len = 0;
  if ((b & 0xF0u) == 0x80u) [[likely]] {
    len = static_cast<size_t>(b & 0x0Fu);
  }
  else if (b == 0xDEu) {
    uint16_t n = 0;
    if (!try_read_be(p, end, n)) [[unlikely]] {
      cur.restore(p);
      return cur.make_err(errc::truncated_data, "truncated big-endian value");
    }
    len = static_cast<size_t>(n);
  }
  else if (b == 0xDFu) {
    uint32_t n = 0;
    if (!try_read_be(p, end, n)) [[unlikely]] {
      cur.restore(p);
      return cur.make_err(errc::truncated_data, "truncated big-endian value");
    }
    len = static_cast<size_t>(n);
  }
  else if (b == 0xC1u) {
    cur.restore(p);
    return make_error(errc::invalid_msgpack_type,
                      static_cast<size_t>(start - cur.begin()),
                      "unused MessagePack format byte 0xC1");
  }
  else {
    cur.restore(p);
    return make_error(errc::type_mismatch,
                      static_cast<size_t>(start - cur.begin()),
                      "expected MessagePack map");
  }
  cur.restore(p);
  if (len > static_cast<size_t>(end - p) / 2u) [[unlikely]] {
    return make_error(errc::truncated_data,
                      static_cast<size_t>(start - cur.begin()),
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
      if (auto r = cur.skip(1u); !r) return r;
      return cur.skip(static_cast<size_t>(*n));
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
