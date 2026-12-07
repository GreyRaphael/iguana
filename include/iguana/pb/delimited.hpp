#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <limits>
#include <ostream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/pb.hpp"

namespace iguana::pb {

template <typename T>
[[nodiscard]] inline expected<void, error> to_pb_delimited(
    const T& value, std::string& output, const write_options& opts = {}) {
  using U = std::remove_cvref_t<T>;
  static_assert(refl::reflectable<U>,
                "Protobuf root type must be a reflectable message struct");

  detail::small_size_vec sizes;
  detail::measure_diag diag{};
  const size_t msg_sz =
      opts.validate_utf8
          ? detail::measure_pb_message<true>(value, sizes, &diag)
          : detail::measure_pb_message<false>(value, sizes, &diag);
  if (diag.code != errc::ok) [[unlikely]] {
    return detail::make_measure_error(diag);
  }

  const size_t len_sz = detail::varint_size(msg_sz);
  const size_t total = len_sz + msg_sz;
  const size_t orig_size = output.size();

#if defined(__cpp_lib_string_resize_and_overwrite) && \
    __cpp_lib_string_resize_and_overwrite >= 202110L
  output.resize_and_overwrite(
      orig_size + total, [&](char* buf, size_t) noexcept {
        detail::pb_raw_writer writer(
            reinterpret_cast<uint8_t*>(buf + orig_size));
        writer.write_varint(msg_sz);
        if (msg_sz > 0) {
          size_t size_idx = 0;
          detail::write_pb_message(value, sizes, size_idx, writer,
                                   diag.blobs.blobs ? &diag.blobs : nullptr);
        }
        return orig_size + total;
      });
#else
  output.resize(orig_size + total);
  detail::pb_raw_writer writer(
      reinterpret_cast<uint8_t*>(output.data() + orig_size));
  writer.write_varint(msg_sz);
  if (msg_sz > 0) {
    size_t size_idx = 0;
    detail::write_pb_message(value, sizes, size_idx, writer,
                             diag.blobs.blobs ? &diag.blobs : nullptr);
  }
#endif
  return {};
}

template <typename T>
[[nodiscard]] inline expected<std::string, error> to_pb_delimited(
    const T& value, const write_options& opts = {}) {
  std::string output;
  auto res = to_pb_delimited(value, output, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return output;
}

template <typename T>
[[nodiscard]] inline expected<void, error> from_pb_delimited(
    T& value, std::string_view& input, const read_options& opts = {}) {
  using U = std::remove_cvref_t<T>;
  static_assert(refl::reflectable<U>,
                "Protobuf root type must be a reflectable message struct");

  if (input.empty()) {
    return make_error(errc::truncated_data, 0,
                      "unexpected end of delimited protobuf input");
  }

  const auto* const begin = reinterpret_cast<const std::byte*>(input.data());
  const auto* p = begin;
  const auto* const end = begin + input.size();
  uint64_t raw_len = 0;
  errc var_err{};
  if (!detail::try_decode_varint(p, end, raw_len, var_err)) [[unlikely]] {
    return make_error(var_err, static_cast<size_t>(p - begin),
                      var_err == errc::truncated_data
                          ? std::string_view("truncated delimited frame length")
                          : std::string_view("delimited frame length overflow"));
  }
  if (raw_len > opts.max_message_size) [[unlikely]] {
    return make_error(errc::buffer_overflow, 0,
                      "delimited protobuf frame exceeds max_message_size");
  }
  if (raw_len > static_cast<size_t>(end - p)) [[unlikely]] {
    return make_error(errc::truncated_data, static_cast<size_t>(p - begin),
                      "delimited protobuf payload exceeds remaining input");
  }

  const size_t msg_len = static_cast<size_t>(raw_len);
  const std::string_view payload(reinterpret_cast<const char*>(p), msg_len);
  auto res = from_pb(value, payload, opts);
  if (!res) {
    return res;
  }

  input.remove_prefix(static_cast<size_t>(p - begin) + msg_len);
  return {};
}

template <typename T>
  requires std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_pb_delimited(
    std::string_view& input, const read_options& opts = {}) {
  T value{};
  auto res = from_pb_delimited(value, input, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return value;
}

template <typename T>
[[nodiscard]] inline expected<void, error> write_pb_delimited(
    std::ostream& os, const T& value, const write_options& opts = {}) {
  auto frame = to_pb_delimited(value, opts);
  if (!frame) {
    return unexpected<error>(std::move(frame).error());
  }
  const size_t max_chunk =
      static_cast<size_t>(std::numeric_limits<std::streamsize>::max());
  size_t written = 0;
  while (written < frame->size()) {
    const size_t n = std::min(frame->size() - written, max_chunk);
    os.write(frame->data() + written, static_cast<std::streamsize>(n));
    if (!os) {
      return make_error(errc::file_write_failed, written,
                        "failed to write delimited protobuf frame to stream");
    }
    written += n;
  }
  return {};
}

template <typename T>
[[nodiscard]] inline expected<bool, error> read_pb_delimited(
    std::istream& is, T& value, const read_options& opts = {}) {
  using U = std::remove_cvref_t<T>;
  static_assert(refl::reflectable<U>,
                "Protobuf root type must be a reflectable message struct");

  uint64_t raw_len = 0;
  size_t varint_bytes = 0;
  while (true) {
    const int ch = is.get();
    if (ch == std::istream::traits_type::eof()) {
      if (is.bad()) {
        return make_error(errc::file_read_failed, varint_bytes,
                          "stream read error while decoding frame length");
      }
      if (varint_bytes == 0) {
        return false;  // Clean EOF at frame boundary.
      }
      return make_error(errc::truncated_data, varint_bytes,
                        "truncated delimited protobuf frame length");
    }
    const uint8_t byte = static_cast<uint8_t>(ch);
    if (varint_bytes == 9u && (byte & 0xFEu) != 0) {
      return make_error(errc::varint_overflow, varint_bytes,
                        "delimited protobuf frame length exceeds 64-bit varint");
    }
    raw_len |= static_cast<uint64_t>(byte & 0x7Fu) << (7u * varint_bytes);
    ++varint_bytes;
    if ((byte & 0x80u) == 0) {
      break;
    }
  }

  if (raw_len > opts.max_message_size) [[unlikely]] {
    return make_error(errc::buffer_overflow, varint_bytes,
                      "delimited protobuf frame exceeds max_message_size");
  }
  if (raw_len == 0) {
    auto res = from_pb(value, std::string_view{}, opts);
    if (!res) {
      return unexpected<error>(std::move(res).error());
    }
    return true;
  }

  std::string payload;
  if (raw_len > static_cast<uint64_t>(payload.max_size())) [[unlikely]] {
    return make_error(errc::buffer_overflow, varint_bytes,
                      "delimited protobuf frame exceeds string capacity");
  }

  // Read in bounded chunks so a corrupted huge length prefix on a short stream
  // fails with truncated_data without attempting a giant upfront allocation.
  const size_t target_len = static_cast<size_t>(raw_len);
  constexpr size_t max_chunk = 65536u;
  size_t total_read = 0;
  while (total_read < target_len) {
    const size_t step = std::min(target_len - total_read, max_chunk);
    const size_t old_sz = payload.size();
    payload.resize(old_sz + step);
    is.read(payload.data() + old_sz, static_cast<std::streamsize>(step));
    const size_t got = static_cast<size_t>(is.gcount());
    total_read += got;
    if (got < step) {
      if (is.bad()) {
        return make_error(errc::file_read_failed, total_read,
                          "stream read error while reading frame payload");
      }
      return make_error(errc::truncated_data, total_read,
                        "truncated delimited protobuf frame payload");
    }
  }

  auto res = from_pb(value, std::string_view(payload), opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return true;
}

}  // namespace iguana::pb
