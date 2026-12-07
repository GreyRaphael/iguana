#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
#include <stdexcept>
#endif

#include "iguana/core/charconv.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/core/utf8.hpp"
#include "refl/static_map.hpp"

using namespace iguana;

namespace {

struct non_default_constructible {
  int v;
  explicit non_default_constructible(int x) : v(x) {}
};

enum class test_color { red = 1, green = 2 };

}  // namespace

TEST_CASE("config byteswap and endian helpers") {
  static_assert(IGUANA_VERSION_MAJOR >= 1);
  static_assert(IGUANA_VERSION_MINOR >= 0);
  static_assert(IGUANA_VERSION_PATCH >= 0);
  static_assert(detail::byteswap(uint16_t{0x1234}) == 0x3412);
  static_assert(detail::byteswap(uint32_t{0x12345678u}) == 0x78563412u);
  static_assert(detail::byteswap(uint64_t{0x0102030405060708ull}) ==
                0x0807060504030201ull);
  CHECK(detail::byteswap(uint32_t{0x11223344u}) == 0x44332211u);

  const uint32_t val = 0x12345678u;
  CHECK(detail::from_little_endian(detail::to_little_endian(val)) == val);
  CHECK(detail::from_big_endian(detail::to_big_endian(val)) == val);
}

TEST_CASE("expected basic and constexpr") {
  constexpr expected<int, errc> ok_val(42);
  constexpr expected<int, errc> err_val(unexpect, errc::invalid_number);
  static_assert(ok_val.has_value());
  static_assert(*ok_val == 42);
  static_assert(!err_val.has_value());
  static_assert(err_val.error() == errc::invalid_number);

  CHECK(ok_val.value_or(0) == 42);
  CHECK(err_val.value_or(99) == 99);
  CHECK(ok_val.error_or(errc::ok) == errc::ok);
  CHECK(err_val.error_or(errc::ok) == errc::invalid_number);

  // Same T and E
  expected<int, int> same_ok(std::in_place, 10);
  expected<int, int> same_err(unexpect, 20);
  CHECK(same_ok.has_value());
  CHECK(*same_ok == 10);
  CHECK(!same_err.has_value());
  CHECK(same_err.error() == 20);
  same_ok = iguana::unexpected<int>(30);
  CHECK(!same_ok.has_value());
  CHECK(same_ok.error() == 30);
  same_ok.emplace(77);
  CHECK(same_ok.has_value());
  CHECK(*same_ok == 77);

  // Non-default-constructible & move-only
  expected<non_default_constructible, std::string> ndc(std::in_place, 123);
  CHECK(ndc->v == 123);
  expected<std::unique_ptr<int>, std::string> ptr(std::make_unique<int>(55));
  auto moved = std::move(ptr);
  CHECK(*moved.value() == 55);

  // Value assignment switching active member
  expected<std::string, std::string> s(unexpect, "err");
  CHECK(!s);
  s = std::string("hello");
  CHECK(s);
  CHECK(*s == "hello");
  s = iguana::unexpected<std::string>("boom");
  CHECK(!s);
  CHECK(s.error() == "boom");
}

TEST_CASE("expected monadic operations and expected<void, E>") {
  auto parse_even = [](int x) -> expected<int, errc> {
    if (x % 2 == 0) return x / 2;
    return iguana::unexpected(errc::invalid_argument);
  };

  expected<int, errc> a(10);
  auto r1 = a.and_then(parse_even)
                .transform([](int v) { return v * 3; })
                .or_else([](errc) -> expected<int, errc> { return -1; });
  CHECK(r1 == 15);

  expected<int, errc> b(7);
  auto r2 = b.and_then(parse_even)
                .transform_error([](errc e) { return static_cast<int>(e); });
  CHECK(!r2);
  CHECK(r2.error() == static_cast<int>(errc::invalid_argument));

  auto r3 = b.and_then(parse_even)
                .or_else([](errc) -> expected<int, errc> { return 999; });
  CHECK(r3 == 999);

  // expected<void, E>
  expected<void, std::string> v_ok;
  CHECK(v_ok.has_value());
  auto v_next = v_ok.transform([]() { return 42; });
  CHECK(v_next == 42);

  expected<void, std::string> v_err(unexpect, "fail");
  CHECK(!v_err.has_value());
  auto v_err2 = v_err.transform_error(
      [](const std::string& e) { return e + "!"; });
  CHECK(!v_err2);
  CHECK(v_err2.error() == "fail!");
  v_err.emplace();
  CHECK(v_err.has_value());
}

TEST_CASE("error describe line and col") {
  static_assert(errc_name(errc::file_open_failed) == "file_open_failed");
  static_assert(errc_name(errc::file_read_failed) == "file_read_failed");
  static_assert(errc_name(errc::file_write_failed) == "file_write_failed");

  std::string_view input = "{\n  \"a\": 1,\n  \"b\": bad\n}";
  const size_t pos = input.find("bad");
  error e{errc::invalid_number, pos, "expected number"};
  auto desc = e.describe(input);
  CHECK(desc.find("[invalid_number]") != std::string::npos);
  CHECK(desc.find("offset 19") != std::string::npos);
  CHECK(desc.find("line 3, col 8") != std::string::npos);
  CHECK(desc.find("expected number") != std::string::npos);
}

TEST_CASE("concepts checks") {
  static_assert(char_type<char>);
  static_assert(char_type<char8_t>);
  static_assert(!char_type<signed char>);
  static_assert(!char_type<unsigned char>);
  static_assert(bool_type<bool>);
  static_assert(!integral_type<bool>);
  static_assert(!integral_type<char>);
  static_assert(integral_type<int8_t>);
  static_assert(integral_type<uint8_t>);
  static_assert(integral_type<int64_t>);
  static_assert(floating_type<double>);
  static_assert(enum_type<test_color>);
  static_assert(string_type<std::string>);
  static_assert(string_view_type<std::string_view>);
  static_assert(string_like<const std::string&>);
  static_assert(optional_type<std::optional<int>>);
  static_assert(smart_ptr_type<std::unique_ptr<int>>);
  static_assert(smart_ptr_type<std::shared_ptr<int>>);
  static_assert(variant_type<std::variant<int, double>>);
  static_assert(pair_type<std::pair<int, std::string>>);
  static_assert(tuple_type<std::tuple<int, double>>);
  static_assert(!tuple_type<std::array<int, 3>>);
  static_assert(fixed_array_type<std::array<int, 3>>);
  static_assert(fixed_array_type<int[4]>);
  static_assert(fixed_array_type<std::span<int>>);
  static_assert(sequence_container<std::vector<int>>);
  static_assert(!sequence_container<std::string>);
  static_assert(!sequence_container<std::array<int, 3>>);
}

TEST_CASE("charconv roundtrip") {
  char buf[64];
  {
    int64_t src = -9223372036854775807LL - 1;
    auto [ptr, ec] = detail::to_chars(buf, buf + sizeof(buf), src);
    REQUIRE(ec == std::errc{});
    int64_t dst = 0;
    auto res = detail::from_chars_exact(
        std::string_view(buf, static_cast<size_t>(ptr - buf)), dst);
    REQUIRE(res.has_value());
    CHECK(dst == src);
  }
  {
    double src = 3.141592653589793;
    auto [ptr, ec] = detail::to_chars(buf, buf + sizeof(buf), src);
    REQUIRE(ec == std::errc{});
    double dst = 0.0;
    auto res = detail::from_chars_exact(
        std::string_view(buf, static_cast<size_t>(ptr - buf)), dst);
    REQUIRE(res.has_value());
    CHECK(dst == doctest::Approx(src));
  }
  {
    uint8_t dst = 0;
    auto res = detail::from_chars_exact("300", dst, 10);
    CHECK(!res.has_value());
    CHECK(res.error().code == errc::number_out_of_range);
    CHECK(res.error().offset == 10);
  }
  {
    int dst = 0;
    auto res = detail::from_chars_exact("12abc", dst, 5);
    CHECK(!res.has_value());
    CHECK(res.error().code == errc::invalid_number);
    CHECK(res.error().offset == 7);
  }
}

TEST_CASE("utf8 encoding, surrogate pairs, and validation") {
  std::string out;
  std::string_view src = "00414E2DD83DDE00";  // 'A', '中', 😀 (U+1F600)
  const char* p = src.data();
  auto r1 = detail::decode_unicode_escape(p, src.data() + src.size(),
                                          src.data(), out);
  REQUIRE(r1.has_value());
  CHECK(out == "A");

  auto r2 = detail::decode_unicode_escape(p, src.data() + src.size(),
                                          src.data(), out);
  REQUIRE(r2.has_value());
  CHECK(out == "A\xE4\xB8\xAD");

  std::string_view emoji_src = "D83D\\uDE00";
  const char* ep = emoji_src.data();
  std::string emoji;
  auto r3 = detail::decode_unicode_escape(
      ep, emoji_src.data() + emoji_src.size(), emoji_src.data(), emoji);
  REQUIRE(r3.has_value());
  CHECK(emoji == "\xF0\x9F\x98\x80");
  CHECK(ep == emoji_src.data() + emoji_src.size());

  // Unpaired surrogates rejected
  std::string_view bad = "D800abc";
  const char* bp = bad.data();
  std::string dummy;
  auto r_bad =
      detail::decode_unicode_escape(bp, bad.data() + bad.size(), bad.data(), dummy);
  CHECK(!r_bad.has_value());
  CHECK(r_bad.error().code == errc::invalid_unicode_escape);

  CHECK(detail::is_valid_utf8("hello 世界 😀"));
  CHECK(!detail::is_valid_utf8("\xFF\xFE"));
  CHECK(!detail::is_valid_utf8("\xED\xA0\x80"));  // surrogate in UTF-8
  CHECK(!detail::is_valid_utf8("\xF4\x90\x80\x80"));  // > U+10FFFF

  // Constexpr + SWAR ASCII fast-path and unaligned non-ASCII / invalid tests
  static_assert(detail::is_valid_utf8("pure ascii constexpr string"));
  static_assert(!detail::is_valid_utf8("\xC0\xAF"));  // overlong 2-byte
  const std::string long_ascii(65, 'a');
  CHECK(detail::is_valid_utf8(long_ascii));
  for (size_t pos = 0; pos < 17; ++pos) {
    std::string valid_unaligned(32, 'x');
    valid_unaligned.insert(pos, "\xE4\xB8\xAD");
    CHECK(detail::is_valid_utf8(valid_unaligned));

    std::string bad_unaligned(32, 'x');
    bad_unaligned[pos] = '\x80';
    CHECK(!detail::is_valid_utf8(bad_unaligned));
  }
  CHECK(!detail::is_valid_utf8("12345678\xE4\xB8"));  // truncated 3-byte
  CHECK(!detail::is_valid_utf8("12345678\xF0\x9F\x98"));  // truncated 4-byte
}

TEST_CASE("static_string_map empty, small linear, and large hash") {
  static constexpr refl::static_string_map<0> empty_map{};
  static_assert(empty_map.empty());
  static_assert(!empty_map.find("a").has_value());

  static constexpr refl::static_string_map<4> small_map(
      std::array<std::string_view, 4>{"id", "name", "email", "active"});
  static_assert(small_map.find("id") == 0);
  static_assert(small_map.find("active") == 3);
  static_assert(!small_map.find("missing").has_value());

  static constexpr std::array<std::string_view, 20> big_keys{
      "f00", "f01", "f02", "f03", "f04", "f05", "f06", "f07", "f08", "f09",
      "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f18", "f19"};
  static constexpr refl::static_string_map<20> big_map(big_keys);
  static_assert(big_map.use_hash);
  static_assert(big_map.find("f00") == 0);
  static_assert(big_map.find("f19") == 19);
  static_assert(!big_map.find("f20").has_value());

  for (size_t i = 0; i < big_keys.size(); ++i) {
    CHECK(big_map.find(big_keys[i]) == i);
  }
  CHECK(!big_map.find("unknown").has_value());
}

TEST_CASE("static_int_map dense and sparse") {
  static constexpr std::array<refl::int_map_entry<uint32_t>, 4> dense_entries{
      {{1, 0}, {2, 1}, {5, 2}, {10, 3}}};
  static constexpr auto dense_map = refl::make_static_int_map<dense_entries>();
  static_assert(decltype(dense_map)::is_dense);
  static_assert(dense_map.find(1) == 0);
  static_assert(dense_map.find(5) == 2);
  static_assert(!dense_map.find(3).has_value());
  static_assert(!dense_map.find(99).has_value());

  static constexpr std::array<refl::int_map_entry<int32_t>, 4> sparse_entries{
      {{-100, 0}, {1, 1}, {1000, 2}, {500000, 3}}};
  static constexpr auto sparse_map =
      refl::make_static_int_map<sparse_entries>();
  static_assert(!decltype(sparse_map)::is_dense);
  static_assert(sparse_map.find(-100) == 0);
  static_assert(sparse_map.find(1000) == 2);
  static_assert(sparse_map.find(500000) == 3);
  static_assert(!sparse_map.find(42).has_value());
}

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
namespace {

struct throwing_val {
  inline static int live_count = 0;
  int v{0};
  bool throw_copy{false};

  explicit throwing_val(int x, bool fail_copy = false)
      : v(x), throw_copy(fail_copy) {
    if (x < 0) {
      throw std::runtime_error("construct failed");
    }
    ++live_count;
  }

  throwing_val(const throwing_val& o) : v(o.v), throw_copy(o.throw_copy) {
    if (throw_copy) {
      throw std::runtime_error("copy failed");
    }
    ++live_count;
  }

  throwing_val(throwing_val&& o) noexcept : v(o.v), throw_copy(o.throw_copy) {
    o.v = 0;
    ++live_count;
  }

  throwing_val& operator=(const throwing_val& o) {
    if (o.throw_copy) {
      throw std::runtime_error("copy assign failed");
    }
    v = o.v;
    throw_copy = o.throw_copy;
    return *this;
  }

  throwing_val& operator=(throwing_val&& o) noexcept {
    v = o.v;
    throw_copy = o.throw_copy;
    o.v = 0;
    return *this;
  }

  ~throwing_val() { --live_count; }
};

struct throwing_slow_val {
  inline static int live_count = 0;
  int v{0};
  bool throw_copy{false};

  explicit throwing_slow_val(int x, bool fail_copy = false)
      : v(x), throw_copy(fail_copy) {
    if (x < 0) {
      throw std::runtime_error("slow construct failed");
    }
    ++live_count;
  }

  throwing_slow_val(const throwing_slow_val& o)
      : v(o.v), throw_copy(o.throw_copy) {
    if (throw_copy) {
      throw std::runtime_error("slow copy failed");
    }
    ++live_count;
  }

  throwing_slow_val(throwing_slow_val&& o)
      : v(o.v), throw_copy(o.throw_copy) {
    if (throw_copy) {
      throw std::runtime_error("slow move failed");
    }
    o.v = 0;
    ++live_count;
  }

  throwing_slow_val& operator=(const throwing_slow_val&) = default;
  throwing_slow_val& operator=(throwing_slow_val&&) = default;
  ~throwing_slow_val() { --live_count; }
};

}  // namespace

TEST_CASE("expected exception safety on copy, assign, and emplace") {
  throwing_val::live_count = 0;
  {
    expected<throwing_val, std::string> src(std::in_place, 42, true);
    CHECK(throwing_val::live_count == 1);
    bool threw = false;
    try {
      auto copy = src;
      (void)copy;
    }
    catch (const std::runtime_error&) {
      threw = true;
    }
    CHECK(threw);
    CHECK(throwing_val::live_count == 1);

    expected<throwing_val, std::string> err_dst(unexpect, "orig_err");
    threw = false;
    try {
      err_dst = src;
    }
    catch (const std::runtime_error&) {
      threw = true;
    }
    CHECK(threw);
    CHECK(!err_dst.has_value());
    CHECK(err_dst.error() == "orig_err");
    CHECK(throwing_val::live_count == 1);

    threw = false;
    try {
      err_dst.emplace(-1);
    }
    catch (const std::runtime_error&) {
      threw = true;
    }
    CHECK(threw);
    CHECK(!err_dst.has_value());
    CHECK(err_dst.error() == "orig_err");

    threw = false;
    try {
      src.emplace(-2);
    }
    catch (const std::runtime_error&) {
      threw = true;
    }
    CHECK(threw);
    CHECK(src.has_value());
    CHECK(src->v == 42);
    CHECK(throwing_val::live_count == 1);
  }
  CHECK(throwing_val::live_count == 0);

  throwing_slow_val::live_count = 0;
  {
    expected<throwing_slow_val, std::string> src(std::in_place, 7, true);
    expected<throwing_slow_val, std::string> err_dst(unexpect, "backup_err");
    bool threw = false;
    try {
      err_dst = src;
    }
    catch (const std::runtime_error&) {
      threw = true;
    }
    CHECK(threw);
    CHECK(!err_dst.has_value());
    CHECK(err_dst.error() == "backup_err");

    threw = false;
    try {
      err_dst.emplace(-3);
    }
    catch (const std::runtime_error&) {
      threw = true;
    }
    CHECK(threw);
    CHECK(!err_dst.has_value());
    CHECK(err_dst.error() == "backup_err");
  }
  CHECK(throwing_slow_val::live_count == 0);
}
#endif
