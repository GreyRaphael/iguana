#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#define IGUANA_VERSION_MAJOR 1
#define IGUANA_VERSION_MINOR 5
#define IGUANA_VERSION_PATCH 0

#if defined(_MSC_VER)
#  define IGUANA_COMPILER_MSVC 1
#  if _MSVC_LANG < 202002L
#    error "iguana requires C++20 or later (pass /std:c++20 /Zc:__cplusplus)"
#  endif
#else
#  define IGUANA_COMPILER_MSVC 0
#  if __cplusplus < 202002L
#    error "iguana requires C++20 or later"
#  endif
#endif

#if defined(__clang__)
#  define IGUANA_COMPILER_CLANG 1
#else
#  define IGUANA_COMPILER_CLANG 0
#endif

#if defined(__GNUC__) && !defined(__clang__)
#  define IGUANA_COMPILER_GCC 1
#else
#  define IGUANA_COMPILER_GCC 0
#endif

#if defined(_WIN32) || defined(_WIN64)
#  define IGUANA_OS_WINDOWS 1
#else
#  define IGUANA_OS_WINDOWS 0
#endif

#if defined(__APPLE__) && defined(__MACH__)
#  define IGUANA_OS_MACOS 1
#else
#  define IGUANA_OS_MACOS 0
#endif

#if defined(__linux__)
#  define IGUANA_OS_LINUX 1
#else
#  define IGUANA_OS_LINUX 0
#endif

#if IGUANA_COMPILER_MSVC
#  define IGUANA_FORCE_INLINE __forceinline
#  define IGUANA_NOINLINE __declspec(noinline)
#else
#  define IGUANA_FORCE_INLINE __attribute__((always_inline)) inline
#  define IGUANA_NOINLINE __attribute__((noinline))
#endif

#if defined(__cpp_impl_reflection) && __cpp_impl_reflection >= 202406L
#  define IGUANA_HAS_CXX26_REFLECTION 1
#elif defined(__cpp_reflection) && __cpp_reflection >= 202406L
#  define IGUANA_HAS_CXX26_REFLECTION 1
#else
#  define IGUANA_HAS_CXX26_REFLECTION 0
#endif

#if IGUANA_COMPILER_MSVC
#  include <cstdlib>
#endif

namespace iguana::detail {

inline void consteval_fail(const char*) noexcept {}

[[nodiscard]] constexpr uint16_t byteswap16(uint16_t v) noexcept {
#if defined(__cpp_lib_byteswap) && __cpp_lib_byteswap >= 202110L
  return std::byteswap(v);
#else
  if (std::is_constant_evaluated()) {
    return static_cast<uint16_t>((v >> 8) | (v << 8));
  }
  else {
#  if IGUANA_COMPILER_GCC || IGUANA_COMPILER_CLANG
    return __builtin_bswap16(v);
#  elif IGUANA_COMPILER_MSVC
    return _byteswap_ushort(v);
#  else
    return static_cast<uint16_t>((v >> 8) | (v << 8));
#  endif
  }
#endif
}

[[nodiscard]] constexpr uint32_t byteswap32(uint32_t v) noexcept {
#if defined(__cpp_lib_byteswap) && __cpp_lib_byteswap >= 202110L
  return std::byteswap(v);
#else
  if (std::is_constant_evaluated()) {
    return ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) |
           ((v & 0x00FF0000u) >> 8) | ((v & 0xFF000000u) >> 24);
  }
  else {
#  if IGUANA_COMPILER_GCC || IGUANA_COMPILER_CLANG
    return __builtin_bswap32(v);
#  elif IGUANA_COMPILER_MSVC
    return _byteswap_ulong(v);
#  else
    return ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) |
           ((v & 0x00FF0000u) >> 8) | ((v & 0xFF000000u) >> 24);
#  endif
  }
#endif
}

[[nodiscard]] constexpr uint64_t byteswap64(uint64_t v) noexcept {
#if defined(__cpp_lib_byteswap) && __cpp_lib_byteswap >= 202110L
  return std::byteswap(v);
#else
  if (std::is_constant_evaluated()) {
    return ((v & 0x00000000000000FFull) << 56) |
           ((v & 0x000000000000FF00ull) << 40) |
           ((v & 0x0000000000FF0000ull) << 24) |
           ((v & 0x00000000FF000000ull) << 8) |
           ((v & 0x000000FF00000000ull) >> 8) |
           ((v & 0x0000FF0000000000ull) >> 24) |
           ((v & 0x00FF000000000000ull) >> 40) |
           ((v & 0xFF00000000000000ull) >> 56);
  }
  else {
#  if IGUANA_COMPILER_GCC || IGUANA_COMPILER_CLANG
    return __builtin_bswap64(v);
#  elif IGUANA_COMPILER_MSVC
    return _byteswap_uint64(v);
#  else
    return ((v & 0x00000000000000FFull) << 56) |
           ((v & 0x000000000000FF00ull) << 40) |
           ((v & 0x0000000000FF0000ull) << 24) |
           ((v & 0x00000000FF000000ull) << 8) |
           ((v & 0x000000FF00000000ull) >> 8) |
           ((v & 0x0000FF0000000000ull) >> 24) |
           ((v & 0x00FF000000000000ull) >> 40) |
           ((v & 0xFF00000000000000ull) >> 56);
#  endif
  }
#endif
}

template <typename T>
[[nodiscard]] constexpr T byteswap(T v) noexcept {
  static_assert(sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 ||
                sizeof(T) == 8);
  if constexpr (sizeof(T) == 1) {
    return v;
  }
  else if constexpr (sizeof(T) == 2) {
    return std::bit_cast<T>(byteswap16(std::bit_cast<uint16_t>(v)));
  }
  else if constexpr (sizeof(T) == 4) {
    return std::bit_cast<T>(byteswap32(std::bit_cast<uint32_t>(v)));
  }
  else {
    return std::bit_cast<T>(byteswap64(std::bit_cast<uint64_t>(v)));
  }
}

template <typename T>
[[nodiscard]] constexpr T to_little_endian(T v) noexcept {
  if constexpr (std::endian::native == std::endian::little) {
    return v;
  }
  else {
    return byteswap(v);
  }
}

template <typename T>
[[nodiscard]] constexpr T from_little_endian(T v) noexcept {
  return to_little_endian(v);
}

template <typename T>
[[nodiscard]] constexpr T to_big_endian(T v) noexcept {
  if constexpr (std::endian::native == std::endian::big) {
    return v;
  }
  else {
    return byteswap(v);
  }
}

template <typename T>
[[nodiscard]] constexpr T from_big_endian(T v) noexcept {
  return to_big_endian(v);
}

}  // namespace iguana::detail
