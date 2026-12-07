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
#include "iguana/json/options.hpp"
#include "iguana/json/reader.hpp"
#include "iguana/json/writer.hpp"

namespace iguana::codec {

template <>
struct codec_traits<json::format> {
  using input_type = std::string_view;
  using output_type = std::string;
  using write_options = json::write_options;
  using read_options = json::read_options;

  template <typename T>
  [[nodiscard]] static expected<void, error> write(
      const T& value, std::string& out, const write_options& opts = {}) {
    const size_t orig_size = out.size();
    string_sink sink(out);
    auto res = json::detail::write_json_value(sink, value, opts, 0);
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
    text_cursor cur(input);
    auto res = json::detail::read_json_value(cur, value, opts, 0);
    if (!res) {
      return res;
    }
    if (auto ws = json::detail::skip_ws_and_comments(cur, opts); !ws) {
      return ws;
    }
    if (!cur.eof()) {
      return cur.make_err(errc::trailing_characters,
                          "trailing characters after JSON root value");
    }
    return {};
  }
};

}  // namespace iguana::codec

namespace iguana {

template <typename T>
[[nodiscard]] inline expected<void, error> to_json(
    const T& value, std::string& output,
    const json::write_options& opts = {}) {
  return codec::codec_traits<json::format>::write(value, output, opts);
}

template <typename T>
[[nodiscard]] inline expected<std::string, error> to_json(
    const T& value, const json::write_options& opts = {}) {
  std::string output;
  auto res = to_json(value, output, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return output;
}

template <typename T>
[[nodiscard]] inline expected<void, error> from_json(
    T& value, std::string_view input, const json::read_options& opts = {}) {
  return codec::codec_traits<json::format>::read(value, input, opts);
}

template <typename T>
  requires std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_json(
    std::string_view input, const json::read_options& opts = {}) {
  T value{};
  auto res = from_json(value, input, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return value;
}

template <typename T>
[[nodiscard]] inline expected<void, error> to_file_json(
    const T& value, const std::filesystem::path& path,
    const json::write_options& opts = {}) {
  return to_file<json::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T>
[[nodiscard]] inline expected<void, error> from_file_json(
    T& value, const std::filesystem::path& path,
    const json::read_options& opts = {}) {
  return from_file<json::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T> && std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_file_json(
    const std::filesystem::path& path, const json::read_options& opts = {}) {
  return from_file<json::format, T>(path, opts);
}

}  // namespace iguana
