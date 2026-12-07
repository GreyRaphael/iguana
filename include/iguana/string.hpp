#pragma once

#include <filesystem>
#include <string>
#include <type_traits>

#include "iguana/codec/codec.hpp"
#include "iguana/codec/file.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/string/options.hpp"
#include "iguana/string/writer.hpp"
#include "refl/meta.hpp"

namespace iguana::codec {

template <>
struct codec_traits<string::format> {
  using output_type = std::string;
  using write_options = string::write_options;

  template <typename T>
  [[nodiscard]] static expected<void, error> write(
      const T& value, std::string& out, const write_options& opts = {}) {
    const size_t orig_size = out.size();
    string_sink sink(out);
    auto res = string::detail::write_string_value(sink, value, opts, 0, true);
    if (res) {
      sink.flush();
    }
    else {
      out.resize(orig_size);
    }
    return res;
  }
};

}  // namespace iguana::codec

namespace iguana {

namespace detail {

template <typename T>
concept reflectable_ptr =
    std::is_pointer_v<std::remove_cvref_t<T>> &&
    refl::reflectable<
        std::remove_cv_t<std::remove_pointer_t<std::remove_cvref_t<T>>>>;

}  // namespace detail

template <typename T>
  requires (!detail::reflectable_ptr<T>)
inline void to_string(const T& value, std::string& output,
                      const string::write_options& opts = {}) {
  [[maybe_unused]] auto res =
      codec::codec_traits<string::format>::write(value, output, opts);
}

template <typename T>
  requires (!detail::reflectable_ptr<T>)
[[nodiscard]] inline std::string to_string(
    const T& value, const string::write_options& opts = {}) {
  std::string output;
  output.reserve(256);
  to_string(value, output, opts);
  return output;
}

template <typename T>
  requires refl::reflectable<std::remove_const_t<T>>
inline void to_string(T* ptr, std::string& output,
                      const string::write_options& opts = {}) {
  if (!ptr) {
    output.append("nullptr", 7);
    return;
  }
  to_string(*ptr, output, opts);
}

template <typename T>
  requires refl::reflectable<std::remove_const_t<T>>
[[nodiscard]] inline std::string to_string(
    T* ptr, const string::write_options& opts = {}) {
  if (!ptr) {
    return "nullptr";
  }
  return to_string(*ptr, opts);
}

template <typename T>
  requires (!detail::reflectable_ptr<T>)
[[nodiscard]] inline expected<void, error> to_file_string(
    const T& value, const std::filesystem::path& path,
    const string::write_options& opts = {}) {
  return to_file<string::format>(value, path, opts);
}

template <typename T>
  requires refl::reflectable<std::remove_const_t<T>>
[[nodiscard]] inline expected<void, error> to_file_string(
    T* ptr, const std::filesystem::path& path,
    const string::write_options& opts = {}) {
  if (!ptr) {
    return codec::file_detail::write_file_bytes(path, "nullptr");
  }
  return to_file_string(*ptr, path, opts);
}

}  // namespace iguana
