#pragma once

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <system_error>
#include <type_traits>

#include "iguana/core/concepts.hpp"
#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"

namespace iguana::detail {

inline constexpr char digits100[201] =
    "0001020304050607080910111213141516171819"
    "2021222324252627282930313233343536373839"
    "4041424344454647484950515253545556575859"
    "6061626364656667686970717273747576777879"
    "8081828384858687888990919293949596979899";

template <integral_type T>
IGUANA_FORCE_INLINE char* fast_itoa(char* out, T value) noexcept {
  using U = std::remove_cvref_t<T>;
  uint64_t uv = 0;
  if constexpr (std::is_signed_v<U>) {
    if (value < 0) {
      *out++ = '-';
      uv = uint64_t{0} - static_cast<uint64_t>(static_cast<int64_t>(value));
    }
    else {
      uv = static_cast<uint64_t>(value);
    }
  }
  else {
    uv = static_cast<uint64_t>(value);
  }

  if (uv < 10u) [[likely]] {
    *out++ = static_cast<char>('0' + uv);
    return out;
  }
  if (uv < 100u) {
    std::memcpy(out, digits100 + uv * 2u, 2);
    return out + 2;
  }

  char tmp[24];
  char* p = tmp + 24;
  if (uv <= 0xFFFFFFFFull) {
    uint32_t v32 = static_cast<uint32_t>(uv);
    while (v32 >= 100u) {
      const uint32_t q = v32 / 100u;
      const uint32_t r = v32 - q * 100u;
      v32 = q;
      p -= 2;
      std::memcpy(p, digits100 + r * 2u, 2);
    }
    if (v32 >= 10u) {
      p -= 2;
      std::memcpy(p, digits100 + v32 * 2u, 2);
    }
    else {
      *--p = static_cast<char>('0' + v32);
    }
  }
  else {
    while (uv >= 100u) {
      const uint64_t q = uv / 100u;
      const uint64_t r = uv - q * 100u;
      uv = q;
      p -= 2;
      std::memcpy(p, digits100 + r * 2u, 2);
    }
    if (uv >= 10u) {
      p -= 2;
      std::memcpy(p, digits100 + uv * 2u, 2);
    }
    else {
      *--p = static_cast<char>('0' + uv);
    }
  }
  const size_t len = static_cast<size_t>((tmp + 24) - p);
  std::memcpy(out, p, len);
  return out + len;
}

template <arithmetic_type T>
[[nodiscard]] inline std::to_chars_result to_chars(char* first, char* last,
                                                   T value) noexcept {
  using U = std::remove_cvref_t<T>;
  return std::to_chars(first, last, static_cast<U>(value));
}

template <arithmetic_type T>
[[nodiscard]] inline expected<const char*, error> from_chars(
    const char* first, const char* last, T& value,
    size_t base_offset = 0) noexcept {
  using U = std::remove_cvref_t<T>;
  U tmp{};
  auto [ptr, ec] = std::from_chars(first, last, tmp);
  if (ec == std::errc{}) {
    value = tmp;
    return ptr;
  }
  if (ec == std::errc::result_out_of_range) {
    return make_error(errc::number_out_of_range, base_offset,
                      "numeric value out of range");
  }
  return make_error(errc::invalid_number, base_offset,
                    "invalid numeric format");
}

template <arithmetic_type T>
[[nodiscard]] inline expected<void, error> from_chars_exact(
    std::string_view sv, T& value, size_t base_offset = 0) noexcept {
  if (sv.empty()) {
    return make_error(errc::invalid_number, base_offset,
                      "empty numeric input");
  }
  auto res = from_chars(sv.data(), sv.data() + sv.size(), value, base_offset);
  if (!res) {
    return unexpected<error>(res.error());
  }
  if (*res != sv.data() + sv.size()) {
    return make_error(errc::invalid_number,
                      base_offset + static_cast<size_t>(*res - sv.data()),
                      "trailing characters in number");
  }
  return {};
}

}  // namespace iguana::detail
