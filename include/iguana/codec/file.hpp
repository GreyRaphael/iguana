#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>

#include "iguana/codec/codec.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"

namespace iguana::codec {

namespace file_detail {

template <typename T>
struct is_const_byte_span : std::false_type {};

template <size_t Extent>
struct is_const_byte_span<std::span<const std::byte, Extent>>
    : std::true_type {};

}  // namespace file_detail

// Top-level borrowing views cannot safely outlive the temporary file buffer
// allocated inside from_file_* calls.
template <typename T>
concept file_borrowing_view =
    string_view_type<T> ||
    file_detail::is_const_byte_span<std::remove_cvref_t<T>>::value;

template <typename T>
concept file_deserializable = !file_borrowing_view<T>;

template <typename Format>
concept file_writable_format =
    std::same_as<typename codec_traits<Format>::output_type, std::string> &&
    requires { typename codec_traits<Format>::write_options; };

template <typename Format>
concept file_readable_format =
    std::convertible_to<std::string_view,
                        typename codec_traits<Format>::input_type> &&
    requires { typename codec_traits<Format>::read_options; };

namespace file_detail {

[[nodiscard]] inline expected<std::string, error> read_file_bytes(
    const std::filesystem::path& path) {
  if (path.empty()) {
    return make_error(errc::file_open_failed, 0, "file path is empty");
  }

  std::error_code ec{};
  const auto st = std::filesystem::status(path, ec);
  if (!ec && std::filesystem::is_directory(st)) {
    return make_error(errc::file_open_failed, 0, "path is a directory");
  }

  std::ifstream ifs(path, std::ios::in | std::ios::binary);
  if (!ifs.is_open()) {
    return make_error(errc::file_open_failed, 0,
                      "failed to open file for reading");
  }

  std::string content;
  if (!ec && std::filesystem::is_regular_file(st)) {
    std::error_code size_ec{};
    const auto fsize = std::filesystem::file_size(path, size_ec);
    if (!size_ec && fsize > 0) {
      constexpr auto max_stream_read =
          static_cast<uintmax_t>(std::numeric_limits<std::streamsize>::max());
      const auto max_string_size = static_cast<uintmax_t>(content.max_size());
      if (fsize > max_string_size || fsize > max_stream_read) {
        return make_error(errc::file_read_failed, 0,
                          "file size exceeds addressable buffer limit");
      }

      const auto target = static_cast<size_t>(fsize);
      content.resize(target);
      ifs.read(content.data(), static_cast<std::streamsize>(target));
      const auto got = static_cast<size_t>(ifs.gcount());
      if (ifs.bad()) {
        return make_error(errc::file_read_failed, got, "failed to read file");
      }
      if (got < target) {
        content.resize(got);
        return content;
      }

      // Probe for EOF so regular files that grew between stat and read fall
      // through to the chunked loop without truncating trailing bytes.
      const auto next = ifs.peek();
      if (next == std::ifstream::traits_type::eof()) {
        if (ifs.bad()) {
          return make_error(errc::file_read_failed, got,
                            "failed to read file");
        }
        return content;
      }
      ifs.clear();
    }
  }

  std::array<char, 8192> chunk{};
  while (true) {
    ifs.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
    const auto got = static_cast<size_t>(ifs.gcount());
    if (got > 0) {
      content.append(chunk.data(), got);
    }
    if (ifs.eof()) {
      break;
    }
    if (ifs.fail() || ifs.bad()) {
      return make_error(errc::file_read_failed, content.size(),
                        "failed to read file");
    }
  }

  return content;
}

[[nodiscard]] inline expected<void, error> write_file_bytes(
    const std::filesystem::path& path, std::string_view data) {
  if (path.empty()) {
    return make_error(errc::file_open_failed, 0, "file path is empty");
  }

  std::error_code ec{};
  if (std::filesystem::is_directory(path, ec)) {
    return make_error(errc::file_open_failed, 0, "path is a directory");
  }

  std::ofstream ofs(path, std::ios::out | std::ios::binary | std::ios::trunc);
  if (!ofs.is_open()) {
    return make_error(errc::file_open_failed, 0,
                      "failed to open file for writing");
  }

  const size_t max_chunk =
      static_cast<size_t>(std::numeric_limits<std::streamsize>::max());
  size_t written = 0;
  while (written < data.size()) {
    const size_t n = std::min(data.size() - written, max_chunk);
    ofs.write(data.data() + written, static_cast<std::streamsize>(n));
    if (!ofs) {
      return make_error(errc::file_write_failed, written,
                        "failed to write file");
    }
    written += n;
  }

  ofs.flush();
  if (!ofs) {
    return make_error(errc::file_write_failed, data.size(),
                      "failed to flush file");
  }

  ofs.close();
  if (ofs.fail()) {
    return make_error(errc::file_write_failed, data.size(),
                      "failed to close file");
  }

  return {};
}

}  // namespace file_detail

}  // namespace iguana::codec

namespace iguana {

template <typename Format, typename T>
  requires codec::file_writable_format<Format>
[[nodiscard]] inline expected<void, error> to_file(
    const T& value, const std::filesystem::path& path,
    const typename codec_traits<Format>::write_options& opts = {}) {
  return serialize<Format>(value, opts).and_then(
      [&path](const std::string& bytes) -> expected<void, error> {
        return codec::file_detail::write_file_bytes(path, bytes);
      });
}

template <typename Format, typename T>
  requires codec::file_readable_format<Format> && codec::file_deserializable<T>
[[nodiscard]] inline expected<void, error> from_file(
    T& value, const std::filesystem::path& path,
    const typename codec_traits<Format>::read_options& opts = {}) {
  return codec::file_detail::read_file_bytes(path).and_then(
      [&value, &opts](const std::string& bytes) -> expected<void, error> {
        return deserialize<Format>(value, std::string_view(bytes), opts);
      });
}

template <typename Format, typename T>
  requires codec::file_readable_format<Format> &&
           codec::file_deserializable<T> && std::default_initializable<T>
[[nodiscard]] inline expected<T, error> from_file(
    const std::filesystem::path& path,
    const typename codec_traits<Format>::read_options& opts = {}) {
  T value{};
  auto res = from_file<Format>(value, path, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return value;
}

}  // namespace iguana