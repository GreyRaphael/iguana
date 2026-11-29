#pragma once

#include <concepts>
#include <type_traits>
#include <utility>

#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"

namespace iguana::codec {

// Format customization point. Each format (json, yaml, pb, future json5/toml/
// msgpack/cbor) specializes codec_traits<Format> with:
//   using input_type = ...;
//   using output_type = ...;
//   using write_options = ...;
//   using read_options = ...;
//   template <typename T> static expected<void, error> write(const T&, output_type&, const write_options&);
//   template <typename T> static expected<void, error> read(T&, input_type, const read_options&);
template <typename Format>
struct codec_traits;

// User-extensible type codec customization point.
// Specialize custom_codec<T, Format> for format-specific encoding/decoding,
// or custom_codec<T> (Format = void) for generic cross-format handling.
template <typename T, typename Format = void>
struct custom_codec;

template <typename T, typename Format, typename Sink, typename Opts>
concept has_format_custom_writer = requires(const T& v, Sink& sink,
                                             const Opts& opts) {
  {
    custom_codec<std::remove_cvref_t<T>, Format>::write(v, sink, opts)
  } -> std::same_as<expected<void, error>>;
};

template <typename T, typename Sink, typename Opts>
concept has_generic_custom_writer = requires(const T& v, Sink& sink,
                                              const Opts& opts) {
  {
    custom_codec<std::remove_cvref_t<T>, void>::write(v, sink, opts)
  } -> std::same_as<expected<void, error>>;
};

template <typename T, typename Format, typename Sink, typename Opts>
concept has_custom_writer =
    has_format_custom_writer<T, Format, Sink, Opts> ||
    has_generic_custom_writer<T, Sink, Opts>;

template <typename T, typename Format, typename Cursor, typename Opts>
concept has_format_custom_reader = requires(T& v, Cursor& cur,
                                             const Opts& opts) {
  {
    custom_codec<std::remove_cvref_t<T>, Format>::read(v, cur, opts)
  } -> std::same_as<expected<void, error>>;
};

template <typename T, typename Cursor, typename Opts>
concept has_generic_custom_reader = requires(T& v, Cursor& cur,
                                              const Opts& opts) {
  {
    custom_codec<std::remove_cvref_t<T>, void>::read(v, cur, opts)
  } -> std::same_as<expected<void, error>>;
};

template <typename T, typename Format, typename Cursor, typename Opts>
concept has_custom_reader =
    has_format_custom_reader<T, Format, Cursor, Opts> ||
    has_generic_custom_reader<T, Cursor, Opts>;

template <typename Format, typename T, typename Sink, typename Opts>
[[nodiscard]] constexpr expected<void, error> invoke_custom_writer(
    const T& v, Sink& sink, const Opts& opts) {
  using U = std::remove_cvref_t<T>;
  if constexpr (has_format_custom_writer<U, Format, Sink, Opts>) {
    return custom_codec<U, Format>::write(v, sink, opts);
  }
  else {
    return custom_codec<U, void>::write(v, sink, opts);
  }
}

template <typename Format, typename T, typename Cursor, typename Opts>
[[nodiscard]] constexpr expected<void, error> invoke_custom_reader(
    T& v, Cursor& cur, const Opts& opts) {
  using U = std::remove_cvref_t<T>;
  if constexpr (has_format_custom_reader<U, Format, Cursor, Opts>) {
    return custom_codec<U, Format>::read(v, cur, opts);
  }
  else {
    return custom_codec<U, void>::read(v, cur, opts);
  }
}

}  // namespace iguana::codec

namespace iguana {

using codec::codec_traits;
using codec::custom_codec;

template <typename Format, typename T>
[[nodiscard]] inline expected<void, error> serialize(
    const T& value, typename codec_traits<Format>::output_type& output,
    const typename codec_traits<Format>::write_options& opts = {}) {
  return codec_traits<Format>::write(value, output, opts);
}

template <typename Format, typename T>
[[nodiscard]] inline expected<typename codec_traits<Format>::output_type, error>
serialize(const T& value,
          const typename codec_traits<Format>::write_options& opts = {}) {
  typename codec_traits<Format>::output_type out{};
  auto res = codec_traits<Format>::write(value, out, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return out;
}

template <typename Format, typename T>
[[nodiscard]] inline expected<void, error> deserialize(
    T& value, typename codec_traits<Format>::input_type input,
    const typename codec_traits<Format>::read_options& opts = {}) {
  return codec_traits<Format>::read(value, input, opts);
}

template <typename Format, typename T>
  requires std::default_initializable<T>
[[nodiscard]] inline expected<T, error> deserialize(
    typename codec_traits<Format>::input_type input,
    const typename codec_traits<Format>::read_options& opts = {}) {
  T value{};
  auto res = codec_traits<Format>::read(value, input, opts);
  if (!res) {
    return unexpected<error>(std::move(res).error());
  }
  return value;
}

}  // namespace iguana
