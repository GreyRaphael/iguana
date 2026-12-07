#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <type_traits>

#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"

namespace iguana::detail {

[[nodiscard]] constexpr size_t encode_utf8(uint32_t cp,
                                           char (&out)[4]) noexcept {
  if (cp <= 0x7Fu) {
    out[0] = static_cast<char>(cp);
    return 1;
  }
  if (cp <= 0x7FFu) {
    out[0] = static_cast<char>(0xC0u | (cp >> 6));
    out[1] = static_cast<char>(0x80u | (cp & 0x3Fu));
    return 2;
  }
  if (cp >= 0xD800u && cp <= 0xDFFFu) {
    return 0;  // UTF-16 surrogate code points are not valid UTF-8
  }
  if (cp <= 0xFFFFu) {
    out[0] = static_cast<char>(0xE0u | (cp >> 12));
    out[1] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
    out[2] = static_cast<char>(0x80u | (cp & 0x3Fu));
    return 3;
  }
  if (cp <= 0x10FFFFu) {
    out[0] = static_cast<char>(0xF0u | (cp >> 18));
    out[1] = static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
    out[2] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
    out[3] = static_cast<char>(0x80u | (cp & 0x3Fu));
    return 4;
  }
  return 0;
}

[[nodiscard]] constexpr int hex_digit_value(unsigned char ch) noexcept {
  if (ch >= '0' && ch <= '9') {
    return ch - '0';
  }
  if (ch >= 'a' && ch <= 'f') {
    return 10 + (ch - 'a');
  }
  if (ch >= 'A' && ch <= 'F') {
    return 10 + (ch - 'A');
  }
  return -1;
}

[[nodiscard]] constexpr expected<uint16_t, error> decode_hex4(
    const char* p, size_t offset = 0) noexcept {
  uint16_t val = 0;
  for (size_t i = 0; i < 4; ++i) {
    const int d = hex_digit_value(static_cast<unsigned char>(p[i]));
    if (d < 0) {
      return make_error(errc::invalid_unicode_escape, offset + i,
                        "invalid hex digit in \\uXXXX escape");
    }
    val = static_cast<uint16_t>((val << 4) | static_cast<uint16_t>(d));
  }
  return val;
}

// Decodes \uXXXX (and UTF-16 surrogate pairs \uD800..\uDBFF\uDC00..\uDFFF).
// Expects `cur` to point immediately after `\u` (at the first hex digit).
[[nodiscard]] inline expected<void, error> decode_unicode_escape(
    const char*& cur, const char* end, const char* base, std::string& out) {
  if (end - cur < 4) {
    return make_error(errc::invalid_unicode_escape,
                      static_cast<size_t>(cur - base),
                      "incomplete \\uXXXX unicode escape");
  }
  auto hi_res = decode_hex4(cur, static_cast<size_t>(cur - base));
  if (!hi_res) {
    return unexpected<error>(hi_res.error());
  }
  const uint16_t hi = *hi_res;
  cur += 4;

  uint32_t cp = hi;
  if (hi >= 0xD800u && hi <= 0xDBFFu) {
    if (end - cur < 6 || cur[0] != '\\' || cur[1] != 'u') {
      return make_error(errc::invalid_unicode_escape,
                        static_cast<size_t>(cur - base),
                        "unpaired high surrogate in unicode escape");
    }
    auto lo_res = decode_hex4(cur + 2, static_cast<size_t>(cur + 2 - base));
    if (!lo_res) {
      return unexpected<error>(lo_res.error());
    }
    const uint16_t lo = *lo_res;
    if (lo < 0xDC00u || lo > 0xDFFFu) {
      return make_error(errc::invalid_unicode_escape,
                        static_cast<size_t>(cur + 2 - base),
                        "expected low surrogate in \\uXXXX escape");
    }
    cur += 6;
    cp = 0x10000u +
         ((static_cast<uint32_t>(hi - 0xD800u) << 10) |
          static_cast<uint32_t>(lo - 0xDC00u));
  }
  else if (hi >= 0xDC00u && hi <= 0xDFFFu) {
    return make_error(errc::invalid_unicode_escape,
                      static_cast<size_t>(cur - 4 - base),
                      "unpaired low surrogate in unicode escape");
  }

  char buf[4];
  const size_t n = encode_utf8(cp, buf);
  if (n == 0) {
    return make_error(errc::invalid_unicode_escape,
                      static_cast<size_t>(cur - base),
                      "invalid unicode code point");
  }
  out.append(buf, n);
  return {};
}

[[nodiscard]] constexpr bool is_valid_utf8(std::string_view sv) noexcept {
  size_t i = 0;
  const size_t n = sv.size();
  while (i < n) {
    if (!std::is_constant_evaluated()) {
      while (i + 8u <= n) {
        uint64_t word = 0;
        std::memcpy(&word, sv.data() + i, 8);
        if ((word & 0x8080808080808080ULL) != 0) {
          break;
        }
        i += 8u;
      }
      if (i >= n) {
        break;
      }
    }
    const unsigned char b0 = static_cast<unsigned char>(sv[i]);
    if (b0 <= 0x7Fu) {
      ++i;
      continue;
    }
    if (b0 >= 0xC2u && b0 <= 0xDFu) {
      if (i + 1 >= n) {
        return false;
      }
      const unsigned char b1 = static_cast<unsigned char>(sv[i + 1]);
      if ((b1 & 0xC0u) != 0x80u) {
        return false;
      }
      i += 2;
      continue;
    }
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
      if (i + 2 >= n) {
        return false;
      }
      const unsigned char b1 = static_cast<unsigned char>(sv[i + 1]);
      const unsigned char b2 = static_cast<unsigned char>(sv[i + 2]);
      if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) {
        return false;
      }
      if (b0 == 0xE0u && b1 < 0xA0u) {
        return false;  // overlong
      }
      if (b0 == 0xEDu && b1 >= 0xA0u) {
        return false;  // surrogate U+D800..U+DFFF
      }
      i += 3;
      continue;
    }
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
      if (i + 3 >= n) {
        return false;
      }
      const unsigned char b1 = static_cast<unsigned char>(sv[i + 1]);
      const unsigned char b2 = static_cast<unsigned char>(sv[i + 2]);
      const unsigned char b3 = static_cast<unsigned char>(sv[i + 3]);
      if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u ||
          (b3 & 0xC0u) != 0x80u) {
        return false;
      }
      if (b0 == 0xF0u && b1 < 0x90u) {
        return false;  // overlong
      }
      if (b0 == 0xF4u && b1 > 0x8Fu) {
        return false;  // > U+10FFFF
      }
      i += 4;
      continue;
    }
    return false;
  }
  return true;
}

}  // namespace iguana::detail
