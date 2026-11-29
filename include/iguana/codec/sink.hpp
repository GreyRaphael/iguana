#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "iguana/core/config.hpp"

namespace iguana::codec {

class string_sink {
 public:
  explicit string_sink(std::string& out) noexcept : out_(out) {}
  string_sink(const string_sink&) = delete;
  string_sink& operator=(const string_sink&) = delete;

  ~string_sink() { flush(); }

  void reserve(size_t cap) { out_.reserve(cap); }

  IGUANA_FORCE_INLINE void push_back(char ch) {
    if (pos_ == buf_size) [[unlikely]] {
      flush();
    }
    buf_[pos_++] = ch;
  }

  IGUANA_FORCE_INLINE void append(const char* data, size_t len) {
    if (len == 0) {
      return;
    }
    if (len <= buf_size - pos_) [[likely]] {
      std::memcpy(buf_ + pos_, data, len);
      pos_ += len;
      return;
    }
    flush();
    if (len <= buf_size) {
      std::memcpy(buf_, data, len);
      pos_ = len;
    }
    else {
      out_.append(data, len);
    }
  }

  IGUANA_FORCE_INLINE void append(std::string_view sv) {
    append(sv.data(), sv.size());
  }

  inline void append_chars(size_t count, char ch) {
    if (count == 0) {
      return;
    }
    if (count <= buf_size - pos_) [[likely]] {
      std::memset(buf_ + pos_, static_cast<unsigned char>(ch), count);
      pos_ += count;
      return;
    }
    flush();
    out_.append(count, ch);
  }

  void flush() {
    if (pos_ > 0) {
      out_.append(buf_, pos_);
      pos_ = 0;
    }
  }

  [[nodiscard]] size_t written_size() const noexcept {
    return out_.size() + pos_;
  }

 private:
  static constexpr size_t buf_size = 512;
  std::string& out_;
  char buf_[buf_size]{};
  size_t pos_{0};
};

template <typename Buffer = std::string>
class byte_sink {
 public:
  explicit byte_sink(Buffer& out) noexcept : out_(out) {}
  byte_sink(const byte_sink&) = delete;
  byte_sink& operator=(const byte_sink&) = delete;

  void reserve(size_t cap) { out_.reserve(cap); }

  IGUANA_FORCE_INLINE void push_byte(uint8_t b) {
    if constexpr (std::same_as<Buffer, std::string>) {
      out_.push_back(static_cast<char>(b));
    }
    else {
      out_.push_back(static_cast<std::byte>(b));
    }
  }

  IGUANA_FORCE_INLINE void append_bytes(const void* data, size_t len) {
    if (len == 0) {
      return;
    }
    if constexpr (std::same_as<Buffer, std::string>) {
      out_.append(static_cast<const char*>(data), len);
    }
    else {
      const auto* p = static_cast<const std::byte*>(data);
      out_.insert(out_.end(), p, p + len);
    }
  }

  IGUANA_FORCE_INLINE void append_bytes(std::string_view sv) {
    append_bytes(sv.data(), sv.size());
  }

  template <typename T>
  IGUANA_FORCE_INLINE void write_le(T val) {
    const T le = detail::to_little_endian(val);
    append_bytes(&le, sizeof(T));
  }

  template <typename T>
  IGUANA_FORCE_INLINE void write_be(T val) {
    const T be = detail::to_big_endian(val);
    append_bytes(&be, sizeof(T));
  }

  [[nodiscard]] size_t size() const noexcept { return out_.size(); }

 private:
  Buffer& out_;
};

}  // namespace iguana::codec
