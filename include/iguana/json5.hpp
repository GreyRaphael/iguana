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
#include "iguana/json/reader.hpp"
#include "iguana/json/writer.hpp"
#include "iguana/json5/options.hpp"

namespace iguana::codec {

template <>
struct codec_traits<json5::format> {
  using input_type = std::string_view;
  using output_type = std::string;
  using write_options = json5::write_options;
  using read_options = json5::read_options;

  template <typename T>
  [[nodiscard]] static expected<void, error> write(
      const T& value, std::string& out, const write_options& opts = {}) {
    const size_t orig_size = out.size();
    string_sink sink(out);
    auto res =
        json::detail::write_json_value_ex<true, json5::format>(sink, value, opts,
                                                               0);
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
    if (input.size() >= 3 && static_cast<unsigned char>(input[0]) == 0xEFu &&
        static_cast<unsigned char>(input[1]) == 0xBBu &&
        static_cast<unsigned char>(input[2]) == 0xBFu) {
      input.remove_prefix(3);
    }
    text_cursor cur(input);
    auto res =
        json::detail::read_json_value_ex<true, json5::format>(cur, value, opts,
                                                              0);
    if (!res) {
      return res;
    }
    if (auto ws = json::detail::skip_ws_and_comments_ex<true>(cur, opts); !ws) {
      return ws;
    }
    if (!cur.eof()) {
      return cur.make_err(errc::trailing_characters,
                          "trailing characters after JSON5 root value");
    }
    return {};
  }
};

}  // namespace iguana::codec

namespace iguana {

template <typename T>
[[nodiscard]] inline expected<void, error> to_json5(
    const T& value, std::string& output,
    const json5::write_options& opts = {}) {
  return codec::codec_traits<json5::format>::write(value, output, opts);
}

template <typename T>
[[nodiscard]] inline expected<std::string, error> to_json5(
    const T& value, const json5::write_options& opts = {}) {
  std::string output;
  auto res = to_json5(value, output, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return output;
}

template <typename T>
[[nodiscard]] inline expected<void, error> from_json5(
    T& value, std::string_view input, const json5::read_options& opts = {}) {
  return codec::codec_traits<json5::format>::read(value, input, opts);
}

template <typename T>
  requires std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_json5(
    std::string_view input, const json5::read_options& opts = {}) {
  T value{};
  auto res = from_json5(value, input, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return value;
}

template <typename T>
[[nodiscard]] inline expected<void, error> to_file_json5(
    const T& value, const std::filesystem::path& path,
    const json5::write_options& opts = {}) {
  return to_file<json5::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T>
[[nodiscard]] inline expected<void, error> from_file_json5(
    T& value, const std::filesystem::path& path,
    const json5::read_options& opts = {}) {
  return from_file<json5::format>(value, path, opts);
}

template <typename T>
  requires codec::file_deserializable<T> && std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_file_json5(
    const std::filesystem::path& path, const json5::read_options& opts = {}) {
  return from_file<json5::format, T>(path, opts);
}

}  // namespace iguana
