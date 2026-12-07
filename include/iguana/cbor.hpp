#pragma once

#include <concepts>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

#include "iguana/cbor/options.hpp"
#include "iguana/cbor/reader.hpp"
#include "iguana/cbor/wire.hpp"
#include "iguana/cbor/writer.hpp"
#include "iguana/codec/codec.hpp"
#include "iguana/codec/cursor.hpp"
#include "iguana/codec/file.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"

namespace iguana::codec {

template <>
struct codec_traits<cbor::format> {
  using input_type = std::string_view;
  using output_type = std::string;
  using write_options = cbor::write_options;
  using read_options = cbor::read_options;

  template <typename T>
  [[nodiscard]] static expected<void, error> write(
      const T& value, std::string& out, const write_options& opts = {}) {
    const size_t orig_size = out.size();
    byte_sink<std::string> sink(out);
    auto res = cbor::detail::write_cbor_value(sink, value, opts);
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
    auto res = cbor::detail::read_cbor_value(cur, value, opts, 0);
    if (!res) {
      return res;
    }
    if (!cur.eof()) {
      return cur.make_err(errc::trailing_characters,
                          "trailing bytes after CBOR root value");
    }
    return {};
  }
};

}  // namespace iguana::codec

namespace iguana {

template <typename T>
[[nodiscard]] inline expected<void, error> to_cbor(
    const T& value, std::string& output, const cbor::write_options& opts = {}) {
  return codec::codec_traits<cbor::format>::write(value, output, opts);
}

template <typename T>
[[nodiscard]] inline expected<std::string, error> to_cbor(
    const T& value, const cbor::write_options& opts = {}) {
  std::string output;
  auto res = to_cbor(value, output, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return output;
}

template <typename T>
[[nodiscard]] inline expected<void, error> from_cbor(
    T& value, std::string_view input, const cbor::read_options& opts = {}) {
  return codec::codec_traits<cbor::format>::read(value, input, opts);
}

template <typename T>
  requires std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_cbor(
    std::string_view input, const cbor::read_options& opts = {}) {
  T value{};
  auto res = from_cbor(value, input, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return value;
}

template <typename T>
[[nodiscard]] inline expected<void, error> to_file_cbor(
    const T& value, const std::filesystem::path& path,
    const cbor::write_options& opts = {}) {
  return to_file<cbor::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T>
[[nodiscard]] inline expected<void, error> from_file_cbor(
    T& value, const std::filesystem::path& path,
    const cbor::read_options& opts = {}) {
  return from_file<cbor::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T> && std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_file_cbor(
    const std::filesystem::path& path, const cbor::read_options& opts = {}) {
  return from_file<cbor::format, T>(path, opts);
}

}  // namespace iguana
