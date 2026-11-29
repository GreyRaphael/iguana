#pragma once

#include <cstddef>
#include <string_view>

namespace iguana::refl {

template <size_t N>
struct fixed_string {
  static_assert(N >= 1, "fixed_string requires null terminator");
  char data[N]{};

  constexpr fixed_string() = default;
  constexpr fixed_string(const char (&str)[N]) noexcept {
    for (size_t i = 0; i < N; ++i) {
      data[i] = str[i];
    }
  }

  [[nodiscard]] constexpr std::string_view view() const noexcept {
    return std::string_view(data, N - 1);
  }

  [[nodiscard]] constexpr operator std::string_view() const noexcept {
    return view();
  }

  [[nodiscard]] constexpr size_t size() const noexcept { return N - 1; }
  [[nodiscard]] constexpr bool empty() const noexcept { return N <= 1; }

  template <size_t M>
  friend constexpr bool operator==(const fixed_string& a,
                                   const fixed_string<M>& b) noexcept {
    return a.view() == b.view();
  }
};

template <size_t N>
fixed_string(const char (&)[N]) -> fixed_string<N>;

}  // namespace iguana::refl
