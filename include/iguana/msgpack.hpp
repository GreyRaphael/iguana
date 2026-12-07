#pragma once

#include <concepts>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

#include "iguana/codec/codec.hpp"
#include "iguana/codec/cursor.hpp"
#include "iguana/codec/file.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/msgpack/options.hpp"
#include "iguana/msgpack/reader.hpp"
#include "iguana/msgpack/wire.hpp"
#include "iguana/msgpack/writer.hpp"

namespace iguana::codec {

template <>
struct codec_traits<msgpack::format> {
  using input_type = std::string_view;
  using output_type = std::string;
  using write_options = msgpack::write_options;
  using read_options = msgpack::read_options;

  template <typename T>
  [[nodiscard]] static expected<void, error> write(
      const T& value, std::string& out, const write_options& opts = {}) {
    const size_t orig_size = out.size();
    byte_sink<std::string> sink(out);
    auto res = msgpack::detail::write_msgpack_value(sink, value, opts);
    if (res) {
      sink.flush();
    }
    else {
      out.resize(orig_size);
    }
    return res;
  }

  template <typename T>
  [[nodiscard]] static expected<void, error> read(
      T& value, std::string_view input, const read_options& opts = {}) {
    binary_cursor cur(input);
    auto res = msgpack::detail::read_msgpack_value(cur, value, opts, 0);
    if (!res) {
      return res;
    }
    if (!cur.eof()) {
      return cur.make_err(errc::trailing_characters,
                          "trailing bytes after MessagePack root value");
    }
    return {};
  }
};

}  // namespace iguana::codec

namespace iguana {

template <typename T>
[[nodiscard]] inline expected<void, error> to_msgpack(
    const T& value, std::string& output,
    const msgpack::write_options& opts = {}) {
  return codec::codec_traits<msgpack::format>::write(value, output, opts);
}

template <typename T>
[[nodiscard]] inline expected<std::string, error> to_msgpack(
    const T& value, const msgpack::write_options& opts = {}) {
  std::string output;
  auto res = to_msgpack(value, output, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return output;
}

template <typename T>
[[nodiscard]] inline expected<void, error> from_msgpack(
    T& value, std::string_view input,
    const msgpack::read_options& opts = {}) {
  return codec::codec_traits<msgpack::format>::read(value, input, opts);
}

template <typename T>
  requires std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_msgpack(
    std::string_view input, const msgpack::read_options& opts = {}) {
  T value{};
  auto res = from_msgpack(value, input, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return value;
}

template <typename T>
[[nodiscard]] inline expected<void, error> to_file_msgpack(
    const T& value, const std::filesystem::path& path,
    const msgpack::write_options& opts = {}) {
  return to_file<msgpack::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T>
[[nodiscard]] inline expected<void, error> from_file_msgpack(
    T& value, const std::filesystem::path& path,
    const msgpack::read_options& opts = {}) {
  return from_file<msgpack::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T> && std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_file_msgpack(
    const std::filesystem::path& path,
    const msgpack::read_options& opts = {}) {
  return from_file<msgpack::format, T>(path, opts);
}

}  // namespace iguana
