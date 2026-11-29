#pragma once

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "iguana/codec/cursor.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"

namespace iguana::cbor::detail {

struct cbor_head {
  uint8_t major{};
  uint8_t ai{};
  uint64_t arg{};
  bool indefinite{false};
};

// Encodes CBOR initial byte (major << 5 | ai) and shortest big-endian argument.
template <typename Buffer>
inline void write_head(codec::byte_sink<Buffer>& sink, uint8_t major,
                       uint64_t arg) {
  const uint8_t m = static_cast<uint8_t>((major & 0x07u) << 5);
  if (arg <= 23u) {
    sink.push_byte(static_cast<uint8_t>(m | static_cast<uint8_t>(arg)));
  }
  else if (arg <= 0xFFu) {
    sink.push_byte(static_cast<uint8_t>(m | 24u));
    sink.push_byte(static_cast<uint8_t>(arg));
  }
  else if (arg <= 0xFFFFu) {
    sink.push_byte(static_cast<uint8_t>(m | 25u));
    sink.write_be(static_cast<uint16_t>(arg));
  }
  else if (arg <= 0xFFFFFFFFu) {
    sink.push_byte(static_cast<uint8_t>(m | 26u));
    sink.write_be(static_cast<uint32_t>(arg));
  }
  else {
    sink.push_byte(static_cast<uint8_t>(m | 27u));
    sink.write_be(arg);
  }
}

template <typename Buffer>
inline void write_uint(codec::byte_sink<Buffer>& sink, uint64_t v) {
  write_head(sink, 0u, v);
}

template <typename Buffer>
inline void write_int(codec::byte_sink<Buffer>& sink, int64_t v) {
  if (v >= 0) {
    write_head(sink, 0u, static_cast<uint64_t>(v));
  }
  else {
    // Two's complement identity without signed overflow UB: -1 - v == ~uint64_t(v)
    const uint64_t arg = ~static_cast<uint64_t>(v);
    write_head(sink, 1u, arg);
  }
}

template <typename Buffer>
inline void write_null(codec::byte_sink<Buffer>& sink) {
  sink.push_byte(uint8_t{0xF6u});
}

template <typename Buffer>
inline void write_bool(codec::byte_sink<Buffer>& sink, bool v) {
  sink.push_byte(v ? uint8_t{0xF5u} : uint8_t{0xF4u});
}

template <typename Buffer>
inline void write_float16_bits(codec::byte_sink<Buffer>& sink, uint16_t h) {
  sink.push_byte(uint8_t{0xF9u});
  sink.write_be(h);
}

template <typename Buffer>
inline void write_float32(codec::byte_sink<Buffer>& sink, float v) {
  sink.push_byte(uint8_t{0xFAu});
  sink.write_be(std::bit_cast<uint32_t>(v));
}

template <typename Buffer>
inline void write_float64(codec::byte_sink<Buffer>& sink, double v) {
  sink.push_byte(uint8_t{0xFBu});
  sink.write_be(std::bit_cast<uint64_t>(v));
}

[[nodiscard]] inline float half_to_float(uint16_t h) noexcept {
  const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
  const uint32_t exp = (h >> 10) & 0x1Fu;
  const uint32_t mant = h & 0x03FFu;

  if (exp == 0u) {
    if (mant == 0u) {
      return std::bit_cast<float>(sign);
    }
    uint32_t m = mant;
    uint32_t e32 = 113u;
    while ((m & 0x0400u) == 0u) {
      m <<= 1u;
      --e32;
    }
    return std::bit_cast<float>(sign | (e32 << 23) | ((m & 0x03FFu) << 13));
  }
  if (exp == 31u) {
    return std::bit_cast<float>(sign | 0x7F800000u | (mant << 13));
  }
  const uint32_t e32 = exp + 112u;
  return std::bit_cast<float>(sign | (e32 << 23) | (mant << 13));
}

// Returns true iff float32 value f is losslessly representable in IEEE 754 binary16
// (excluding NaN, which deterministic mode canonicalizes directly to 0x7E00).
[[nodiscard]] inline bool try_float32_to_half(float f,
                                              uint16_t& out) noexcept {
  const uint32_t bits = std::bit_cast<uint32_t>(f);
  const uint16_t sign16 = static_cast<uint16_t>((bits >> 16) & 0x8000u);
  const uint32_t exp32 = (bits >> 23) & 0xFFu;
  const uint32_t mant32 = bits & 0x007FFFFFu;

  if (exp32 == 255u) {
    if (mant32 == 0u) {
      out = static_cast<uint16_t>(sign16 | 0x7C00u);
      return true;
    }
    return false;
  }
  if (exp32 == 0u) {
    if (mant32 == 0u) {
      out = sign16;
      return true;
    }
    return false;  // float32 subnormals are too small for binary16
  }
  if (exp32 >= 113u && exp32 <= 142u) {
    if ((mant32 & 0x1FFFu) != 0u) {
      return false;
    }
    const uint32_t exp16 = exp32 - 112u;
    out = static_cast<uint16_t>(sign16 | (exp16 << 10) | (mant32 >> 13));
    return true;
  }
  if (exp32 >= 103u && exp32 <= 112u) {
    const uint32_t sig = 0x00800000u | mant32;
    const uint32_t shift = 126u - exp32;  // range [14..23]
    const uint32_t mask = (uint32_t{1} << shift) - 1u;
    if ((sig & mask) != 0u) {
      return false;
    }
    out = static_cast<uint16_t>(sign16 | (sig >> shift));
    return true;
  }
  return false;
}

template <typename Buffer>
inline void write_float_deterministic(codec::byte_sink<Buffer>& sink,
                                      double v) {
  if (std::isnan(v)) {
    write_float16_bits(sink, uint16_t{0x7E00u});
    return;
  }
  const float f = static_cast<float>(v);
  // Compare raw uint64 bits too so -0.0 and +0.0 stay bit-exact.
  if (std::bit_cast<uint64_t>(static_cast<double>(f)) ==
      std::bit_cast<uint64_t>(v)) {
    uint16_t h = 0;
    if (try_float32_to_half(f, h)) {
      write_float16_bits(sink, h);
    }
    else {
      write_float32(sink, f);
    }
  }
  else {
    write_float64(sink, v);
  }
}

[[nodiscard]] inline expected<cbor_head, error> read_head(
    codec::binary_cursor& cur) noexcept {
  const size_t off = cur.offset();
  auto ib_res = cur.read_u8();
  if (!ib_res) return unexpected<error>(ib_res.error());
  const uint8_t ib = *ib_res;
  const uint8_t major = static_cast<uint8_t>(ib >> 5);
  const uint8_t ai = static_cast<uint8_t>(ib & 0x1Fu);

  if (ai <= 23u) {
    return cbor_head{major, ai, static_cast<uint64_t>(ai), false};
  }
  if (ai == 24u) {
    auto v = cur.read_u8();
    if (!v) return unexpected<error>(v.error());
    if (major == 7u && *v < 32u) {
      return make_error(errc::invalid_cbor_header, off,
                        "invalid two-byte CBOR simple value < 32");
    }
    return cbor_head{major, ai, static_cast<uint64_t>(*v), false};
  }
  if (ai == 25u) {
    auto v = cur.read_be<uint16_t>();
    if (!v) return unexpected<error>(v.error());
    return cbor_head{major, ai, static_cast<uint64_t>(*v), false};
  }
  if (ai == 26u) {
    auto v = cur.read_be<uint32_t>();
    if (!v) return unexpected<error>(v.error());
    return cbor_head{major, ai, static_cast<uint64_t>(*v), false};
  }
  if (ai == 27u) {
    auto v = cur.read_be<uint64_t>();
    if (!v) return unexpected<error>(v.error());
    return cbor_head{major, ai, *v, false};
  }
  if (ai == 31u) {
    if (major == 7u) {
      return make_error(errc::invalid_cbor_break, off,
                        "unexpected CBOR break code 0xFF");
    }
    if (major >= 2u && major <= 5u) {
      return cbor_head{major, ai, 0u, true};
    }
    return make_error(errc::invalid_cbor_header, off,
                      "indefinite length not allowed for CBOR major type");
  }
  return make_error(errc::invalid_cbor_header, off,
                    "reserved CBOR additional info (28..30)");
}

[[nodiscard]] inline expected<void, error> skip_semantic_tags(
    codec::binary_cursor& cur, uint32_t max_depth) noexcept {
  uint32_t tags = 0;
  while (!cur.eof()) {
    auto p = cur.peek_u8();
    if (!p) return unexpected<error>(p.error());
    if ((*p >> 5) != 6u) {
      return {};
    }
    ++tags;
    if (tags > max_depth) {
      return cur.make_err(errc::max_depth_exceeded,
                          "CBOR semantic tag depth exceeded max_depth");
    }
    auto h = read_head(cur);
    if (!h) return unexpected<error>(h.error());
  }
  return {};
}

[[nodiscard]] inline expected<bool, error> peek_is_null_or_undef(
    codec::binary_cursor& cur, uint32_t max_depth) noexcept {
  if (auto t = skip_semantic_tags(cur, max_depth); !t) {
    return unexpected<error>(t.error());
  }
  auto p = cur.peek_u8();
  if (!p) return unexpected<error>(p.error());
  return (*p == 0xF6u || *p == 0xF7u);
}

template <typename IntT>
[[nodiscard]] inline expected<void, error> read_int_checked(
    codec::binary_cursor& cur, IntT& out, uint32_t max_depth) noexcept {
  if (auto t = skip_semantic_tags(cur, max_depth); !t) return t;
  const size_t off = cur.offset();
  auto h_res = read_head(cur);
  if (!h_res) return unexpected<error>(h_res.error());
  const cbor_head& h = *h_res;
  using U = std::remove_cvref_t<IntT>;

  if (h.major == 0u) {
    if (h.arg > static_cast<uint64_t>(std::numeric_limits<U>::max())) {
      return make_error(errc::number_out_of_range, off,
                        "CBOR unsigned integer out of range");
    }
    out = static_cast<U>(h.arg);
    return {};
  }
  if (h.major == 1u) {
    if constexpr (std::is_unsigned_v<U>) {
      return make_error(errc::number_out_of_range, off,
                        "negative CBOR integer for unsigned target");
    }
    else {
      constexpr uint64_t kMaxNegArg =
          static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
      if (h.arg > kMaxNegArg) {
        return make_error(errc::number_out_of_range, off,
                          "CBOR negative integer underflows int64_t");
      }
      const int64_t s = static_cast<int64_t>(~h.arg);
      if (s < static_cast<int64_t>(std::numeric_limits<U>::min())) {
        return make_error(errc::number_out_of_range, off,
                          "CBOR integer out of range for signed target");
      }
      out = static_cast<U>(s);
      return {};
    }
  }
  return make_error(errc::type_mismatch, off, "expected CBOR integer");
}

template <typename FloatT>
[[nodiscard]] inline expected<void, error> read_float_value(
    codec::binary_cursor& cur, FloatT& out, uint32_t max_depth) noexcept {
  if (auto t = skip_semantic_tags(cur, max_depth); !t) return t;
  const size_t off = cur.offset();
  auto h_res = read_head(cur);
  if (!h_res) return unexpected<error>(h_res.error());
  const cbor_head& h = *h_res;

  if (h.major == 7u) {
    if (h.ai == 25u) {
      out = static_cast<FloatT>(half_to_float(static_cast<uint16_t>(h.arg)));
      return {};
    }
    if (h.ai == 26u) {
      out = static_cast<FloatT>(
          std::bit_cast<float>(static_cast<uint32_t>(h.arg)));
      return {};
    }
    if (h.ai == 27u) {
      out = static_cast<FloatT>(std::bit_cast<double>(h.arg));
      return {};
    }
  }
  else if (h.major == 0u) {
    out = static_cast<FloatT>(h.arg);
    return {};
  }
  else if (h.major == 1u) {
    if (h.arg <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
      out = static_cast<FloatT>(static_cast<int64_t>(~h.arg));
    }
    else {
      out = static_cast<FloatT>(-1.0 - static_cast<double>(h.arg));
    }
    return {};
  }
  return make_error(errc::type_mismatch, off,
                    "expected CBOR floating-point or integer");
}

[[nodiscard]] inline expected<void, error> read_bool_value(
    codec::binary_cursor& cur, bool& out, uint32_t max_depth) noexcept {
  if (auto t = skip_semantic_tags(cur, max_depth); !t) return t;
  const size_t off = cur.offset();
  auto h_res = read_head(cur);
  if (!h_res) return unexpected<error>(h_res.error());
  if (h_res->major == 7u && h_res->ai == 20u) {
    out = false;
    return {};
  }
  if (h_res->major == 7u && h_res->ai == 21u) {
    out = true;
    return {};
  }
  return make_error(errc::type_mismatch, off, "expected CBOR boolean");
}

[[nodiscard]] inline expected<std::string_view, error> read_definite_sv(
    codec::binary_cursor& cur, uint8_t expected_major,
    uint32_t max_depth) noexcept {
  if (auto t = skip_semantic_tags(cur, max_depth); !t) {
    return unexpected<error>(t.error());
  }
  const size_t off = cur.offset();
  auto h_res = read_head(cur);
  if (!h_res) return unexpected<error>(h_res.error());
  if (h_res->major != expected_major) {
    return make_error(
        errc::type_mismatch, off,
        expected_major == 2u ? "expected CBOR byte string"
                             : "expected CBOR text string");
  }
  if (h_res->indefinite) {
    return make_error(
        errc::type_mismatch, off,
        "cannot deserialize indefinite-length CBOR string into zero-copy view");
  }
  if (h_res->arg > static_cast<uint64_t>(cur.remaining())) {
    return make_error(errc::truncated_data, off,
                      "CBOR string length exceeds remaining bytes");
  }
  return cur.read_sv(static_cast<size_t>(h_res->arg));
}

template <typename AppendFn>
[[nodiscard]] inline expected<void, error> read_string_or_bytes(
    codec::binary_cursor& cur, uint8_t expected_major, uint32_t max_depth,
    AppendFn&& append_sv) {
  if (auto t = skip_semantic_tags(cur, max_depth); !t) return t;
  const size_t off = cur.offset();
  auto h_res = read_head(cur);
  if (!h_res) return unexpected<error>(h_res.error());
  if (h_res->major != expected_major) {
    return make_error(
        errc::type_mismatch, off,
        expected_major == 2u ? "expected CBOR byte string"
                             : "expected CBOR text string");
  }
  if (!h_res->indefinite) {
    if (h_res->arg > static_cast<uint64_t>(cur.remaining())) {
      return make_error(errc::truncated_data, off,
                        "CBOR string length exceeds remaining bytes");
    }
    auto sv = cur.read_sv(static_cast<size_t>(h_res->arg));
    if (!sv) return unexpected<error>(sv.error());
    append_sv(*sv);
    return {};
  }

  while (true) {
    auto next = cur.peek_u8();
    if (!next) return unexpected<error>(next.error());
    if (*next == 0xFFu) {
      (void)cur.read_u8();
      return {};
    }
    const size_t chunk_off = cur.offset();
    auto chunk = read_head(cur);
    if (!chunk) return unexpected<error>(chunk.error());
    if (chunk->indefinite || chunk->major != expected_major) {
      return make_error(errc::invalid_cbor_header, chunk_off,
                        "invalid chunk inside indefinite CBOR string");
    }
    if (chunk->arg > static_cast<uint64_t>(cur.remaining())) {
      return make_error(errc::truncated_data, chunk_off,
                        "CBOR string chunk exceeds remaining bytes");
    }
    auto sv = cur.read_sv(static_cast<size_t>(chunk->arg));
    if (!sv) return unexpected<error>(sv.error());
    append_sv(*sv);
  }
}

[[nodiscard]] inline expected<void, error> skip_value(
    codec::binary_cursor& cur, uint32_t max_depth, uint32_t depth = 0) noexcept {
  if (depth > max_depth) {
    return cur.make_err(errc::max_depth_exceeded,
                        "CBOR skip exceeded max_depth");
  }
  if (auto t = skip_semantic_tags(cur, max_depth); !t) return t;
  const size_t off = cur.offset();
  auto h_res = read_head(cur);
  if (!h_res) return unexpected<error>(h_res.error());
  const cbor_head& h = *h_res;

  switch (h.major) {
    case 0u:
    case 1u:
    case 7u:
      return {};
    case 2u:
    case 3u: {
      if (!h.indefinite) {
        if (h.arg > static_cast<uint64_t>(cur.remaining())) {
          return make_error(errc::truncated_data, off,
                            "CBOR string skip exceeds remaining bytes");
        }
        return cur.skip(static_cast<size_t>(h.arg));
      }
      while (true) {
        auto next = cur.peek_u8();
        if (!next) return unexpected<error>(next.error());
        if (*next == 0xFFu) {
          (void)cur.read_u8();
          return {};
        }
        const size_t chunk_off = cur.offset();
        auto chunk = read_head(cur);
        if (!chunk) return unexpected<error>(chunk.error());
        if (chunk->indefinite || chunk->major != h.major) {
          return make_error(errc::invalid_cbor_header, chunk_off,
                            "invalid chunk inside indefinite CBOR string");
        }
        if (chunk->arg > static_cast<uint64_t>(cur.remaining())) {
          return make_error(errc::truncated_data, chunk_off,
                            "CBOR string chunk exceeds remaining bytes");
        }
        if (auto sk = cur.skip(static_cast<size_t>(chunk->arg)); !sk) {
          return sk;
        }
      }
    }
    case 4u: {
      if (!h.indefinite) {
        if (h.arg > static_cast<uint64_t>(cur.remaining())) {
          return make_error(errc::truncated_data, off,
                            "CBOR array count exceeds remaining bytes");
        }
        for (uint64_t i = 0; i < h.arg; ++i) {
          if (auto r = skip_value(cur, max_depth, depth + 1); !r) return r;
        }
        return {};
      }
      while (true) {
        auto next = cur.peek_u8();
        if (!next) return unexpected<error>(next.error());
        if (*next == 0xFFu) {
          (void)cur.read_u8();
          return {};
        }
        if (auto r = skip_value(cur, max_depth, depth + 1); !r) return r;
      }
    }
    case 5u: {
      if (!h.indefinite) {
        if (h.arg > static_cast<uint64_t>(cur.remaining() / 2u)) {
          return make_error(errc::truncated_data, off,
                            "CBOR map count exceeds remaining bytes");
        }
        for (uint64_t i = 0; i < h.arg; ++i) {
          if (auto rk = skip_value(cur, max_depth, depth + 1); !rk) return rk;
          if (auto rv = skip_value(cur, max_depth, depth + 1); !rv) return rv;
        }
        return {};
      }
      while (true) {
        auto next = cur.peek_u8();
        if (!next) return unexpected<error>(next.error());
        if (*next == 0xFFu) {
          (void)cur.read_u8();
          return {};
        }
        if (auto rk = skip_value(cur, max_depth, depth + 1); !rk) return rk;
        if (auto rv = skip_value(cur, max_depth, depth + 1); !rv) return rv;
      }
    }
    default:
      return make_error(errc::invalid_cbor_header, off,
                        "unsupported CBOR major type");
  }
}

}  // namespace iguana::cbor::detail
