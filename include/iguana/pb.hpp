#pragma once

#include <concepts>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "iguana/codec/codec.hpp"
#include "iguana/codec/file.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/pb/reader.hpp"
#include "iguana/pb/schema.hpp"
#include "iguana/pb/to_proto.hpp"
#include "iguana/pb/wire.hpp"
#include "iguana/pb/writer.hpp"

namespace iguana::codec {

template <>
struct codec_traits<pb::format> {
  using input_type = std::string_view;
  using output_type = std::string;
  using write_options = pb::write_options;
  using read_options = pb::read_options;

  template <typename T>
  [[nodiscard]] IGUANA_FORCE_INLINE static expected<void, error> write(
      const T& value, std::string& out, const write_options& opts = {}) {
    return pb::detail::write_pb_root(value, out, opts);
  }

  template <typename T>
  [[nodiscard]] IGUANA_FORCE_INLINE static expected<void, error> read(
      T& value, std::string_view input, const read_options& opts = {}) {
    return pb::detail::read_pb_root(value, input, opts);
  }
};

}  // namespace iguana::codec

namespace iguana {

template <typename T>
[[nodiscard]] IGUANA_FORCE_INLINE expected<void, error> to_pb(
    const T& value, std::string& output, const pb::write_options& opts = {}) {
  return codec::codec_traits<pb::format>::write(value, output, opts);
}

template <typename T>
[[nodiscard]] inline expected<std::string, error> to_pb(
    const T& value, const pb::write_options& opts = {}) {
  std::string output;
  auto res = to_pb(value, output, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return output;
}

template <typename T>
[[nodiscard]] IGUANA_FORCE_INLINE size_t pb_size(const T& value) {
  return pb::detail::measure_pb_root(value);
}

template <typename T>
[[nodiscard]] IGUANA_FORCE_INLINE expected<size_t, error> to_pb(
    const T& value, std::span<std::byte> output) {
  return pb::detail::write_pb_to_span(value, output);
}

template <typename T>
[[nodiscard]] IGUANA_FORCE_INLINE expected<void, error> from_pb(
    T& value, std::string_view input, const pb::read_options& opts = {}) {
  return codec::codec_traits<pb::format>::read(value, input, opts);
}

template <typename T>
  requires std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_pb(
    std::string_view input, const pb::read_options& opts = {}) {
  T value{};
  auto res = from_pb(value, input, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return value;
}

template <typename T>
[[nodiscard]] inline expected<void, error> to_file_pb(
    const T& value, const std::filesystem::path& path,
    const pb::write_options& opts = {}) {
  return to_file<pb::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T>
[[nodiscard]] inline expected<void, error> from_file_pb(
    T& value, const std::filesystem::path& path,
    const pb::read_options& opts = {}) {
  return from_file<pb::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T> && std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_file_pb(
    const std::filesystem::path& path, const pb::read_options& opts = {}) {
  return from_file<pb::format, T>(path, opts);
}

}  // namespace iguana
