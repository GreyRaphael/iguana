#pragma once

#include <chrono>
#include <compare>
#include <concepts>
#include <cstdint>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "iguana/core/attrs.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/pb.hpp"
#include "refl/meta.hpp"

namespace iguana::pb::wkt {

// google.protobuf.Empty
struct empty {
  constexpr bool operator==(const empty&) const noexcept = default;
};

// google.protobuf.Timestamp
struct timestamp {
  static constexpr int64_t min_seconds = -62135596800LL;
  static constexpr int64_t max_seconds = 253402300799LL;
  static constexpr int32_t max_nanos = 999999999;

  int64_t seconds{0};
  int32_t nanos{0};

  constexpr auto operator<=>(const timestamp&) const noexcept = default;

  [[nodiscard]] constexpr bool is_valid() const noexcept {
    return seconds >= min_seconds && seconds <= max_seconds && nanos >= 0 &&
           nanos <= max_nanos;
  }

  template <typename Duration>
  [[nodiscard]] static constexpr timestamp from_sys_time(
      std::chrono::sys_time<Duration> tp) noexcept {
    const auto d = tp.time_since_epoch();
    const auto sec = std::chrono::floor<std::chrono::seconds>(d);
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(d - sec);
    return timestamp{static_cast<int64_t>(sec.count()),
                     static_cast<int32_t>(ns.count())};
  }

  template <typename Duration = std::chrono::nanoseconds>
  [[nodiscard]] constexpr std::chrono::sys_time<Duration> to_sys_time()
      const noexcept {
    const auto total =
        std::chrono::seconds(seconds) + std::chrono::nanoseconds(nanos);
    return std::chrono::sys_time<Duration>(
        std::chrono::duration_cast<Duration>(total));
  }
};

// google.protobuf.Duration
struct duration {
  static constexpr int64_t min_seconds = -315576000000LL;
  static constexpr int64_t max_seconds = 315576000000LL;
  static constexpr int32_t max_nanos = 999999999;

  int64_t seconds{0};
  int32_t nanos{0};

  constexpr auto operator<=>(const duration&) const noexcept = default;

  [[nodiscard]] constexpr bool is_valid() const noexcept {
    if (seconds < min_seconds || seconds > max_seconds || nanos < -max_nanos ||
        nanos > max_nanos) {
      return false;
    }
    if (seconds > 0 && nanos < 0) {
      return false;
    }
    if (seconds < 0 && nanos > 0) {
      return false;
    }
    return true;
  }

  template <typename Rep, typename Period>
  [[nodiscard]] static constexpr duration from_chrono(
      std::chrono::duration<Rep, Period> d) noexcept {
    const auto sec = std::chrono::duration_cast<std::chrono::seconds>(d);
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(d - sec);
    return duration{static_cast<int64_t>(sec.count()),
                    static_cast<int32_t>(ns.count())};
  }

  template <typename TargetDuration = std::chrono::nanoseconds>
  [[nodiscard]] constexpr TargetDuration to_chrono() const noexcept {
    const auto total =
        std::chrono::seconds(seconds) + std::chrono::nanoseconds(nanos);
    return std::chrono::duration_cast<TargetDuration>(total);
  }
};

// google.protobuf.Any
struct any {
  static constexpr std::string_view default_type_url_prefix =
      "type.googleapis.com/";

  std::string type_url{};
  std::string value{};

  bool operator==(const any&) const = default;

  [[nodiscard]] std::string_view type_name() const noexcept {
    const auto pos = type_url.rfind('/');
    return (pos == std::string_view::npos)
               ? std::string_view(type_url)
               : std::string_view(type_url).substr(pos + 1);
  }

  [[nodiscard]] bool is_type(std::string_view expected_name) const noexcept {
    return type_name() == expected_name;
  }

  template <typename T>
    requires refl::reflectable<std::remove_cvref_t<T>>
  [[nodiscard]] expected<void, error> pack(
      const T& msg, std::string_view type_name_or_url = {},
      const write_options& opts = {}) {
    std::string encoded;
    auto res = to_pb(msg, encoded, opts);
    if (!res) {
      return res;
    }

    std::string next_url;
    if (type_name_or_url.empty()) {
      const std::string_view name =
          refl::meta<std::remove_cvref_t<T>>::struct_name();
      next_url.reserve(default_type_url_prefix.size() + name.size());
      next_url.append(default_type_url_prefix);
      next_url.append(name);
    }
    else if (type_name_or_url.find('/') == std::string_view::npos) {
      next_url.reserve(default_type_url_prefix.size() + type_name_or_url.size());
      next_url.append(default_type_url_prefix);
      next_url.append(type_name_or_url);
    }
    else {
      next_url.assign(type_name_or_url);
    }

    type_url = std::move(next_url);
    value = std::move(encoded);
    return {};
  }

  template <typename T>
    requires refl::reflectable<std::remove_cvref_t<T>>
  [[nodiscard]] expected<void, error> unpack(
      T& out, const read_options& opts = {}) const {
    return from_pb(out, std::string_view(value), opts);
  }

  template <typename T>
    requires refl::reflectable<std::remove_cvref_t<T>> &&
             std::default_initializable<T>
  [[nodiscard]] expected<T, error> unpack(
      const read_options& opts = {}) const {
    return from_pb<T>(std::string_view(value), opts);
  }
};

// google.protobuf.FieldMask
struct field_mask {
  std::vector<std::string> paths{};
  bool operator==(const field_mask&) const = default;
};

// google.protobuf.*Value wrappers
struct double_value {
  double value{0.0};
  constexpr auto operator<=>(const double_value&) const noexcept = default;
};

struct float_value {
  float value{0.0f};
  constexpr auto operator<=>(const float_value&) const noexcept = default;
};

struct int64_value {
  int64_t value{0};
  constexpr auto operator<=>(const int64_value&) const noexcept = default;
};

struct uint64_value {
  uint64_t value{0};
  constexpr auto operator<=>(const uint64_value&) const noexcept = default;
};

struct int32_value {
  int32_t value{0};
  constexpr auto operator<=>(const int32_value&) const noexcept = default;
};

struct uint32_value {
  uint32_t value{0};
  constexpr auto operator<=>(const uint32_value&) const noexcept = default;
};

struct bool_value {
  bool value{false};
  constexpr auto operator<=>(const bool_value&) const noexcept = default;
};

struct string_value {
  std::string value{};
  auto operator<=>(const string_value&) const = default;
};

struct bytes_value {
  std::string value{};
  auto operator<=>(const bytes_value&) const = default;
};

}  // namespace iguana::pb::wkt

template <>
struct refl::meta_config<iguana::pb::wkt::empty> {
  static constexpr std::string_view name = "Empty";
  static constexpr auto fields = std::tuple<>{};
};

template <>
struct refl::meta_config<iguana::pb::wkt::timestamp> {
  static constexpr std::string_view name = "Timestamp";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::timestamp::seconds>(iguana::pb::tag<1>),
      refl::field<&iguana::pb::wkt::timestamp::nanos>(iguana::pb::tag<2>));
};

template <>
struct refl::meta_config<iguana::pb::wkt::duration> {
  static constexpr std::string_view name = "Duration";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::duration::seconds>(iguana::pb::tag<1>),
      refl::field<&iguana::pb::wkt::duration::nanos>(iguana::pb::tag<2>));
};

template <>
struct refl::meta_config<iguana::pb::wkt::any> {
  static constexpr std::string_view name = "Any";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::any::type_url>(iguana::pb::tag<1>),
      refl::field<&iguana::pb::wkt::any::value>(
          iguana::pb::tag<2>, iguana::pb::bytes, iguana::binary));
};

template <>
struct refl::meta_config<iguana::pb::wkt::field_mask> {
  static constexpr std::string_view name = "FieldMask";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::field_mask::paths>(iguana::pb::tag<1>));
};

template <>
struct refl::meta_config<iguana::pb::wkt::double_value> {
  static constexpr std::string_view name = "DoubleValue";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::double_value::value>(iguana::pb::tag<1>));
};

template <>
struct refl::meta_config<iguana::pb::wkt::float_value> {
  static constexpr std::string_view name = "FloatValue";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::float_value::value>(iguana::pb::tag<1>));
};

template <>
struct refl::meta_config<iguana::pb::wkt::int64_value> {
  static constexpr std::string_view name = "Int64Value";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::int64_value::value>(iguana::pb::tag<1>));
};

template <>
struct refl::meta_config<iguana::pb::wkt::uint64_value> {
  static constexpr std::string_view name = "UInt64Value";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::uint64_value::value>(iguana::pb::tag<1>));
};

template <>
struct refl::meta_config<iguana::pb::wkt::int32_value> {
  static constexpr std::string_view name = "Int32Value";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::int32_value::value>(iguana::pb::tag<1>));
};

template <>
struct refl::meta_config<iguana::pb::wkt::uint32_value> {
  static constexpr std::string_view name = "UInt32Value";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::uint32_value::value>(iguana::pb::tag<1>));
};

template <>
struct refl::meta_config<iguana::pb::wkt::bool_value> {
  static constexpr std::string_view name = "BoolValue";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::bool_value::value>(iguana::pb::tag<1>));
};

template <>
struct refl::meta_config<iguana::pb::wkt::string_value> {
  static constexpr std::string_view name = "StringValue";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::string_value::value>(iguana::pb::tag<1>));
};

template <>
struct refl::meta_config<iguana::pb::wkt::bytes_value> {
  static constexpr std::string_view name = "BytesValue";
  static constexpr auto fields = std::make_tuple(
      refl::field<&iguana::pb::wkt::bytes_value::value>(
          iguana::pb::tag<1>, iguana::pb::bytes, iguana::binary));
};
