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
#include "iguana/toml/datetime.hpp"
#include "iguana/toml/options.hpp"
#include "iguana/toml/reader.hpp"
#include "iguana/toml/writer.hpp"

namespace iguana::codec {

template <>
struct codec_traits<toml::format> {
  using input_type = std::string_view;
  using output_type = std::string;
  using write_options = toml::write_options;
  using read_options = toml::read_options;

  template <typename T>
  [[nodiscard]] static expected<void, error> write(
      const T& value, std::string& out, const write_options& opts = {}) {
    const size_t orig_size = out.size();
    string_sink sink(out);
    auto res = toml::detail::write_toml_root(sink, value, opts);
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
    return toml::detail::read_toml_root(value, input, opts);
  }
};

}  // namespace iguana::codec

namespace iguana {

template <typename T>
[[nodiscard]] inline expected<void, error> to_toml(
    const T& value, std::string& output,
    const toml::write_options& opts = {}) {
  return codec::codec_traits<toml::format>::write(value, output, opts);
}

template <typename T>
[[nodiscard]] inline expected<std::string, error> to_toml(
    const T& value, const toml::write_options& opts = {}) {
  std::string output;
  auto res = to_toml(value, output, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return output;
}

template <typename T>
[[nodiscard]] inline expected<void, error> from_toml(
    T& value, std::string_view input, const toml::read_options& opts = {}) {
  return codec::codec_traits<toml::format>::read(value, input, opts);
}

template <typename T>
  requires std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_toml(
    std::string_view input, const toml::read_options& opts = {}) {
  T value{};
  auto res = from_toml(value, input, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return value;
}

template <typename T>
[[nodiscard]] inline expected<void, error> to_file_toml(
    const T& value, const std::filesystem::path& path,
    const toml::write_options& opts = {}) {
  return to_file<toml::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T>
[[nodiscard]] inline expected<void, error> from_file_toml(
    T& value, const std::filesystem::path& path,
    const toml::read_options& opts = {}) {
  return from_file<toml::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T> && std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_file_toml(
    const std::filesystem::path& path, const toml::read_options& opts = {}) {
  return from_file<toml::format, T>(path, opts);
}

}  // namespace iguana
