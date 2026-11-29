#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>

#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"

namespace iguana::codec {

class text_cursor {
 public:
  constexpr text_cursor() noexcept = default;
  constexpr explicit text_cursor(std::string_view sv) noexcept
      : begin_(sv.data()), cur_(sv.data()), end_(sv.data() + sv.size()) {}
  constexpr text_cursor(const char* begin, const char* cur,
                        const char* end) noexcept
      : begin_(begin), cur_(cur), end_(end) {}

  [[nodiscard]] constexpr bool eof() const noexcept { return cur_ >= end_; }
  [[nodiscard]] constexpr size_t remaining() const noexcept {
    return cur_ < end_ ? static_cast<size_t>(end_ - cur_) : 0;
  }
  [[nodiscard]] constexpr size_t offset() const noexcept {
    return static_cast<size_t>(cur_ - begin_);
  }
  [[nodiscard]] constexpr size_t offset_of(const char* p) const noexcept {
    return static_cast<size_t>(p - begin_);
  }

  [[nodiscard]] constexpr const char* begin() const noexcept { return begin_; }
  [[nodiscard]] constexpr const char* cur() const noexcept { return cur_; }
  [[nodiscard]] constexpr const char* end() const noexcept { return end_; }

  [[nodiscard]] constexpr char peek() const noexcept {
    return eof() ? '\0' : *cur_;
  }
  [[nodiscard]] constexpr char peek(size_t idx) const noexcept {
    return idx < remaining() ? cur_[idx] : '\0';
  }

  constexpr void advance(size_t n = 1) noexcept {
    cur_ = (n <= remaining()) ? (cur_ + n) : end_;
  }

  constexpr void set_cur(const char* p) noexcept { cur_ = p; }

  [[nodiscard]] constexpr const char* save() const noexcept { return cur_; }
  constexpr void restore(const char* pos) noexcept { cur_ = pos; }

  [[nodiscard]] constexpr bool consume(char ch) noexcept {
    if (!eof() && *cur_ == ch) {
      ++cur_;
      return true;
    }
    return false;
  }

  [[nodiscard]] constexpr bool consume(std::string_view sv) noexcept {
    if (remaining() >= sv.size() &&
        std::string_view(cur_, sv.size()) == sv) {
      cur_ += sv.size();
      return true;
    }
    return false;
  }

  constexpr void skip_ascii_ws() noexcept {
    while (cur_ < end_ && (*cur_ == ' ' || *cur_ == '\t' || *cur_ == '\r' ||
                           *cur_ == '\n')) {
      ++cur_;
    }
  }

  [[nodiscard]] constexpr std::string_view view_from(
      const char* start) const noexcept {
    return std::string_view(start, static_cast<size_t>(cur_ - start));
  }

  [[nodiscard]] constexpr unexpected<error> make_err(
      errc code, std::string_view msg = {}) const noexcept {
    return make_error(code, offset(), msg);
  }

  [[nodiscard]] constexpr unexpected<error> make_err_at(
      const char* pos, errc code, std::string_view msg = {}) const noexcept {
    return make_error(code, offset_of(pos), msg);
  }

 private:
  const char* begin_{nullptr};
  const char* cur_{nullptr};
  const char* end_{nullptr};
};

class binary_cursor {
 public:
  constexpr binary_cursor() noexcept = default;

  explicit binary_cursor(std::string_view sv) noexcept
      : begin_(reinterpret_cast<const std::byte*>(sv.data())),
        cur_(begin_),
        end_(begin_ + sv.size()) {}

  constexpr explicit binary_cursor(std::span<const std::byte> sp) noexcept
      : begin_(sp.data()), cur_(sp.data()), end_(sp.data() + sp.size()) {}

  constexpr binary_cursor(const std::byte* begin, const std::byte* cur,
                          const std::byte* end) noexcept
      : begin_(begin), cur_(cur), end_(end) {}

  [[nodiscard]] constexpr bool eof() const noexcept { return cur_ >= end_; }
  [[nodiscard]] constexpr size_t remaining() const noexcept {
    return cur_ < end_ ? static_cast<size_t>(end_ - cur_) : 0;
  }
  [[nodiscard]] constexpr size_t offset() const noexcept {
    return static_cast<size_t>(cur_ - begin_);
  }

  [[nodiscard]] constexpr const std::byte* begin() const noexcept {
    return begin_;
  }
  [[nodiscard]] constexpr const std::byte* cur() const noexcept {
    return cur_;
  }
  [[nodiscard]] constexpr const std::byte* end() const noexcept {
    return end_;
  }

  [[nodiscard]] constexpr const std::byte* save() const noexcept {
    return cur_;
  }
  constexpr void restore(const std::byte* pos) noexcept { cur_ = pos; }

  [[nodiscard]] constexpr expected<uint8_t, error> peek_u8() const noexcept {
    if (eof()) {
      return make_err(errc::truncated_data, "unexpected end of binary input");
    }
    return std::to_integer<uint8_t>(*cur_);
  }

  [[nodiscard]] constexpr expected<uint8_t, error> read_u8() noexcept {
    if (eof()) {
      return make_err(errc::truncated_data, "unexpected end of binary input");
    }
    return std::to_integer<uint8_t>(*cur_++);
  }

  template <typename T>
  [[nodiscard]] inline expected<T, error> read_le() noexcept {
    if (remaining() < sizeof(T)) {
      return make_err(errc::truncated_data, "truncated little-endian value");
    }
    T val{};
    std::memcpy(&val, cur_, sizeof(T));
    cur_ += sizeof(T);
    return detail::from_little_endian(val);
  }

  template <typename T>
  [[nodiscard]] inline expected<T, error> read_be() noexcept {
    if (remaining() < sizeof(T)) {
      return make_err(errc::truncated_data, "truncated big-endian value");
    }
    T val{};
    std::memcpy(&val, cur_, sizeof(T));
    cur_ += sizeof(T);
    return detail::from_big_endian(val);
  }

  [[nodiscard]] inline expected<std::string_view, error> read_sv(
      size_t len) noexcept {
    if (remaining() < len) {
      return make_err(errc::truncated_data, "truncated length-delimited bytes");
    }
    std::string_view sv(reinterpret_cast<const char*>(cur_), len);
    cur_ += len;
    return sv;
  }

  [[nodiscard]] constexpr expected<std::span<const std::byte>, error> read_span(
      size_t len) noexcept {
    if (remaining() < len) {
      return make_err(errc::truncated_data, "truncated byte span");
    }
    std::span<const std::byte> sp(cur_, len);
    cur_ += len;
    return sp;
  }

  [[nodiscard]] constexpr expected<binary_cursor, error> sub_cursor(
      size_t len) noexcept {
    if (remaining() < len) {
      return make_err(errc::truncated_data, "truncated nested binary payload");
    }
    binary_cursor sub(begin_, cur_, cur_ + len);
    cur_ += len;
    return sub;
  }

  [[nodiscard]] constexpr expected<void, error> skip(size_t len) noexcept {
    if (remaining() < len) {
      return make_err(errc::truncated_data, "truncated skip length");
    }
    cur_ += len;
    return {};
  }

  [[nodiscard]] constexpr unexpected<error> make_err(
      errc code, std::string_view msg = {}) const noexcept {
    return make_error(code, offset(), msg);
  }

 private:
  const std::byte* begin_{nullptr};
  const std::byte* cur_{nullptr};
  const std::byte* end_{nullptr};
};

}  // namespace iguana::codec
