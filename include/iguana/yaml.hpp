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
#include "iguana/yaml/options.hpp"
#include "iguana/yaml/reader.hpp"
#include "iguana/yaml/writer.hpp"

namespace iguana::codec {

template <>
struct codec_traits<yaml::format> {
  using input_type = std::string_view;
  using output_type = std::string;
  using write_options = yaml::write_options;
  using read_options = yaml::read_options;

  template <typename T>
  [[nodiscard]] static expected<void, error> write(
      const T& value, std::string& out, const write_options& opts = {}) {
    const size_t orig_size = out.size();
    string_sink sink(out);
    auto res = yaml::detail::write_yaml_inline_or_block(sink, value, opts, 0,
                                                        true, false);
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
    yaml::detail::yaml_state st{};
    if (auto init = yaml::detail::init_yaml_state(st, input); !init) {
      return init;
    }
    auto res = yaml::detail::read_yaml_block_value(st, value, opts, 0,
                                                   st.indent);
    if (!res) {
      return res;
    }
    if (!st.at_eof) {
      return st.cur.make_err(errc::trailing_characters,
                             "trailing YAML content at root");
    }
    return {};
  }
};

}  // namespace iguana::codec

namespace iguana {

template <typename T>
[[nodiscard]] inline expected<void, error> to_yaml(
    const T& value, std::string& output,
    const yaml::write_options& opts = {}) {
  return codec::codec_traits<yaml::format>::write(value, output, opts);
}

template <typename T>
[[nodiscard]] inline expected<std::string, error> to_yaml(
    const T& value, const yaml::write_options& opts = {}) {
  std::string output;
  auto res = to_yaml(value, output, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return output;
}

template <typename T>
[[nodiscard]] inline expected<void, error> from_yaml(
    T& value, std::string_view input, const yaml::read_options& opts = {}) {
  return codec::codec_traits<yaml::format>::read(value, input, opts);
}

template <typename T>
  requires std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_yaml(
    std::string_view input, const yaml::read_options& opts = {}) {
  T value{};
  auto res = from_yaml(value, input, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return value;
}

template <typename T>
[[nodiscard]] inline expected<void, error> to_file_yaml(
    const T& value, const std::filesystem::path& path,
    const yaml::write_options& opts = {}) {
  return to_file<yaml::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T>
[[nodiscard]] inline expected<void, error> from_file_yaml(
    T& value, const std::filesystem::path& path,
    const yaml::read_options& opts = {}) {
  return from_file<yaml::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T> && std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_file_yaml(
    const std::filesystem::path& path, const yaml::read_options& opts = {}) {
  return from_file<yaml::format, T>(path, opts);
}

}  // namespace iguana
