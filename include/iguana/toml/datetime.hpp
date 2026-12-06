#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <variant>

#include "iguana/codec/cursor.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"

namespace iguana::toml {

struct date {
  uint16_t year{};
  uint8_t month{};
  uint8_t day{};
  constexpr bool operator==(const date&) const noexcept = default;
};

struct time {
  uint8_t hour{};
  uint8_t minute{};
  uint8_t second{};
  uint32_t nanosecond{};
  constexpr bool operator==(const time&) const noexcept = default;
};

struct local_datetime {
  date d{};
  time t{};
  constexpr bool operator==(const local_datetime&) const noexcept = default;
};

struct offset_datetime {
  date d{};
  time t{};
  int16_t offset_minutes{};
  constexpr bool operator==(const offset_datetime&) const noexcept = default;
};

namespace detail {

template <typename T>
concept toml_datetime_type =
    std::same_as<std::remove_cvref_t<T>, date> ||
    std::same_as<std::remove_cvref_t<T>, time> ||
    std::same_as<std::remove_cvref_t<T>, local_datetime> ||
    std::same_as<std::remove_cvref_t<T>, offset_datetime>;

[[nodiscard]] constexpr bool is_leap_year(uint16_t year) noexcept {
  return (year % 4u == 0u && year % 100u != 0u) || (year % 400u == 0u);
}

[[nodiscard]] constexpr uint8_t days_in_month(uint16_t year,
                                               uint8_t month) noexcept {
  switch (month) {
    case 1:
    case 3:
    case 5:
    case 7:
    case 8:
    case 10:
    case 12:
      return 31;
    case 4:
    case 6:
    case 9:
    case 11:
      return 30;
    case 2:
      return is_leap_year(year) ? 29 : 28;
    default:
      return 0;
  }
}

[[nodiscard]] constexpr bool is_valid_date(const date& d) noexcept {
  if (d.year > 9999u || d.month < 1u || d.month > 12u) {
    return false;
  }
  return d.day >= 1u && d.day <= days_in_month(d.year, d.month);
}

[[nodiscard]] constexpr bool is_valid_time(const time& t) noexcept {
  return t.hour <= 23u && t.minute <= 59u && t.second <= 60u &&
         t.nanosecond < 1000000000u;
}

[[nodiscard]] constexpr bool is_valid_offset(int16_t offset_minutes) noexcept {
  return offset_minutes >= -1439 && offset_minutes <= 1439;
}

inline void append_2digits(char* out, uint8_t v) noexcept {
  out[0] = static_cast<char>('0' + (v / 10u));
  out[1] = static_cast<char>('0' + (v % 10u));
}

inline void append_4digits(char* out, uint16_t v) noexcept {
  out[0] = static_cast<char>('0' + ((v / 1000u) % 10u));
  out[1] = static_cast<char>('0' + ((v / 100u) % 10u));
  out[2] = static_cast<char>('0' + ((v / 10u) % 10u));
  out[3] = static_cast<char>('0' + (v % 10u));
}

[[nodiscard]] inline expected<void, error> write_date_literal(
    codec::string_sink& sink, const date& d) {
  if (!is_valid_date(d)) {
    return make_error(errc::invalid_datetime, 0, "invalid TOML date value");
  }
  char buf[10];
  append_4digits(buf, d.year);
  buf[4] = '-';
  append_2digits(buf + 5, d.month);
  buf[7] = '-';
  append_2digits(buf + 8, d.day);
  sink.append(buf, sizeof(buf));
  return {};
}

[[nodiscard]] inline expected<void, error> write_time_literal(
    codec::string_sink& sink, const time& t) {
  if (!is_valid_time(t)) {
    return make_error(errc::invalid_datetime, 0, "invalid TOML time value");
  }
  char buf[18];
  append_2digits(buf, t.hour);
  buf[2] = ':';
  append_2digits(buf + 3, t.minute);
  buf[5] = ':';
  append_2digits(buf + 6, t.second);
  size_t len = 8;
  if (t.nanosecond > 0) {
    buf[8] = '.';
    uint32_t ns = t.nanosecond;
    for (int i = 8; i >= 0; --i) {
      buf[9 + i] = static_cast<char>('0' + (ns % 10u));
      ns /= 10u;
    }
    len = 18;
    while (len > 9 && buf[len - 1] == '0') {
      --len;
    }
  }
  sink.append(buf, len);
  return {};
}

[[nodiscard]] inline expected<void, error> write_datetime(
    codec::string_sink& sink, const date& d) {
  return write_date_literal(sink, d);
}

[[nodiscard]] inline expected<void, error> write_datetime(
    codec::string_sink& sink, const time& t) {
  return write_time_literal(sink, t);
}

[[nodiscard]] inline expected<void, error> write_datetime(
    codec::string_sink& sink, const local_datetime& dt) {
  if (auto r = write_date_literal(sink, dt.d); !r) {
    return r;
  }
  sink.push_back('T');
  return write_time_literal(sink, dt.t);
}

[[nodiscard]] inline expected<void, error> write_datetime(
    codec::string_sink& sink, const offset_datetime& dt) {
  if (!is_valid_offset(dt.offset_minutes)) {
    return make_error(errc::invalid_datetime, 0,
                      "invalid TOML timezone offset");
  }
  if (auto r = write_date_literal(sink, dt.d); !r) {
    return r;
  }
  sink.push_back('T');
  if (auto r = write_time_literal(sink, dt.t); !r) {
    return r;
  }
  if (dt.offset_minutes == 0) {
    sink.push_back('Z');
    return {};
  }
  const int abs_min = dt.offset_minutes < 0 ? -dt.offset_minutes
                                            : dt.offset_minutes;
  char tz[6];
  tz[0] = dt.offset_minutes < 0 ? '-' : '+';
  append_2digits(tz + 1, static_cast<uint8_t>(abs_min / 60));
  tz[3] = ':';
  append_2digits(tz + 4, static_cast<uint8_t>(abs_min % 60));
  sink.append(tz, sizeof(tz));
  return {};
}

[[nodiscard]] constexpr bool is_ascii_digit(char ch) noexcept {
  return ch >= '0' && ch <= '9';
}

[[nodiscard]] constexpr bool is_toml_value_delim(char ch) noexcept {
  return ch == '\0' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' ||
         ch == '#' || ch == ',' || ch == ']' || ch == '}';
}

[[nodiscard]] inline bool parse_fixed_digits(codec::text_cursor& cur,
                                             size_t count,
                                             uint32_t& out) noexcept {
  if (cur.remaining() < count) {
    return false;
  }
  uint32_t val = 0;
  for (size_t i = 0; i < count; ++i) {
    const char ch = cur.peek(i);
    if (!is_ascii_digit(ch)) {
      return false;
    }
    val = val * 10u + static_cast<uint32_t>(ch - '0');
  }
  cur.advance(count);
  out = val;
  return true;
}

[[nodiscard]] inline bool starts_like_datetime(
    const codec::text_cursor& cur) noexcept {
  size_t i = 0;
  while (i < cur.remaining() && is_ascii_digit(cur.peek(i))) {
    ++i;
  }
  if (i == 0 || i >= cur.remaining()) {
    return false;
  }
  const char next = cur.peek(i);
  return next == '-' || next == ':';
}

[[nodiscard]] inline expected<time, error> parse_time_part(
    codec::text_cursor& cur, size_t start_off) noexcept {
  uint32_t hh = 0;
  uint32_t mm = 0;
  uint32_t ss = 0;
  if (!parse_fixed_digits(cur, 2, hh) || !cur.consume(':') ||
      !parse_fixed_digits(cur, 2, mm) || !cur.consume(':') ||
      !parse_fixed_digits(cur, 2, ss)) {
    return make_error(errc::invalid_datetime, start_off,
                      "invalid TOML time format (expected HH:MM:SS)");
  }
  uint32_t ns = 0;
  if (cur.consume('.')) {
    if (cur.eof() || !is_ascii_digit(cur.peek())) {
      return cur.make_err(errc::invalid_datetime,
                          "expected digits after decimal point in TOML time");
    }
    uint32_t scale = 100000000u;
    while (!cur.eof() && is_ascii_digit(cur.peek())) {
      if (scale > 0) {
        ns += static_cast<uint32_t>(cur.peek() - '0') * scale;
        scale /= 10u;
      }
      cur.advance();
    }
  }
  time t{static_cast<uint8_t>(hh), static_cast<uint8_t>(mm),
         static_cast<uint8_t>(ss), ns};
  if (!is_valid_time(t)) {
    return make_error(errc::invalid_datetime, start_off,
                      "TOML time component out of range");
  }
  return t;
}

using parsed_datetime = std::variant<date, time, local_datetime, offset_datetime>;

[[nodiscard]] inline expected<parsed_datetime, error> parse_datetime_literal(
    codec::text_cursor& cur) noexcept {
  const size_t start_off = cur.offset();

  // Check local_time first: HH:MM:SS
  if (cur.remaining() >= 3 && is_ascii_digit(cur.peek(0)) &&
      is_ascii_digit(cur.peek(1)) && cur.peek(2) == ':') {
    auto t = parse_time_part(cur, start_off);
    if (!t) {
      return unexpected<error>(std::move(t).error());
    }
    if (!is_toml_value_delim(cur.peek())) {
      return cur.make_err(errc::invalid_datetime,
                          "unexpected trailing characters in TOML time");
    }
    return parsed_datetime{*t};
  }

  uint32_t yr = 0;
  uint32_t mo = 0;
  uint32_t dy = 0;
  if (!parse_fixed_digits(cur, 4, yr) || !cur.consume('-') ||
      !parse_fixed_digits(cur, 2, mo) || !cur.consume('-') ||
      !parse_fixed_digits(cur, 2, dy)) {
    return make_error(errc::invalid_datetime, start_off,
                      "invalid TOML date format (expected YYYY-MM-DD)");
  }
  date d{static_cast<uint16_t>(yr), static_cast<uint8_t>(mo),
         static_cast<uint8_t>(dy)};
  if (!is_valid_date(d)) {
    return make_error(errc::invalid_datetime, start_off,
                      "TOML calendar date out of range");
  }

  bool has_time = false;
  if (cur.peek() == 'T' || cur.peek() == 't') {
    cur.advance();
    has_time = true;
  }
  else if (cur.peek() == ' ' && cur.remaining() >= 4 &&
           is_ascii_digit(cur.peek(1)) && is_ascii_digit(cur.peek(2)) &&
           cur.peek(3) == ':') {
    cur.advance();
    has_time = true;
  }

  if (!has_time) {
    if (!is_toml_value_delim(cur.peek())) {
      return cur.make_err(errc::invalid_datetime,
                          "unexpected trailing characters in TOML date");
    }
    return parsed_datetime{d};
  }

  auto t = parse_time_part(cur, start_off);
  if (!t) {
    return unexpected<error>(std::move(t).error());
  }

  if (cur.peek() == 'Z' || cur.peek() == 'z') {
    cur.advance();
    if (!is_toml_value_delim(cur.peek())) {
      return cur.make_err(errc::invalid_datetime,
                          "unexpected trailing characters in TOML datetime");
    }
    return parsed_datetime{offset_datetime{d, *t, 0}};
  }
  if (cur.peek() == '+' || cur.peek() == '-') {
    const int sign = cur.peek() == '-' ? -1 : 1;
    cur.advance();
    uint32_t oh = 0;
    uint32_t om = 0;
    if (!parse_fixed_digits(cur, 2, oh) || !cur.consume(':') ||
        !parse_fixed_digits(cur, 2, om) || oh > 23u || om > 59u) {
      return make_error(errc::invalid_datetime, cur.offset(),
                        "invalid TOML timezone offset");
    }
    if (!is_toml_value_delim(cur.peek())) {
      return cur.make_err(errc::invalid_datetime,
                          "unexpected trailing characters in TOML datetime");
    }
    const int16_t mins = static_cast<int16_t>(sign * static_cast<int>(oh * 60u + om));
    return parsed_datetime{offset_datetime{d, *t, mins}};
  }

  if (!is_toml_value_delim(cur.peek())) {
    return cur.make_err(errc::invalid_datetime,
                        "unexpected trailing characters in TOML datetime");
  }
  return parsed_datetime{local_datetime{d, *t}};
}

}  // namespace detail

}  // namespace iguana::toml
