#pragma once

#include <concepts>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

#include "iguana/codec/codec.hpp"
#include "iguana/codec/file.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/ini/options.hpp"
#include "iguana/ini/reader.hpp"
#include "iguana/ini/writer.hpp"

namespace iguana::codec {

template <>
struct codec_traits<ini::format> {
  using input_type = std::string_view;
  using output_type = std::string;
  using write_options = ini::write_options;
  using read_options = ini::read_options;

  template <typename T>
  [[nodiscard]] static expected<void, error> write(
      const T& value, std::string& out, const write_options& opts = {}) {
    const size_t orig_size = out.size();
    string_sink sink(out);
    auto res = ini::detail::write_ini_root(sink, value, opts);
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
    return ini::detail::read_ini_root(value, input, opts);
  }
};

}  // namespace iguana::codec

namespace iguana {

template <typename T>
[[nodiscard]] inline expected<void, error> to_ini(
    const T& value, std::string& output,
    const ini::write_options& opts = {}) {
  return codec::codec_traits<ini::format>::write(value, output, opts);
}

template <typename T>
[[nodiscard]] inline expected<std::string, error> to_ini(
    const T& value, const ini::write_options& opts = {}) {
  std::string output;
  auto res = to_ini(value, output, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return output;
}

template <typename T>
[[nodiscard]] inline expected<void, error> from_ini(
    T& value, std::string_view input, const ini::read_options& opts = {}) {
  return codec::codec_traits<ini::format>::read(value, input, opts);
}

template <typename T>
  requires std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_ini(
    std::string_view input, const ini::read_options& opts = {}) {
  T value{};
  auto res = from_ini(value, input, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return value;
}

template <typename T>
[[nodiscard]] inline expected<void, error> to_file_ini(
    const T& value, const std::filesystem::path& path,
    const ini::write_options& opts = {}) {
  return to_file<ini::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T>
[[nodiscard]] inline expected<void, error> from_file_ini(
    T& value, const std::filesystem::path& path,
    const ini::read_options& opts = {}) {
  return from_file<ini::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T> && std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_file_ini(
    const std::filesystem::path& path, const ini::read_options& opts = {}) {
  return from_file<ini::format, T>(path, opts);
}

}  // namespace iguana
