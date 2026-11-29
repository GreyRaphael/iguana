#pragma once

#include <charconv>
#include <cstddef>
#include <string_view>
#include <system_error>
#include <type_traits>

#include "iguana/core/concepts.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"

namespace iguana::detail {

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
