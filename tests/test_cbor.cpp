#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
#include <stdexcept>
#endif

#include "iguana/cbor.hpp"

namespace cbor_test {

enum class role : int32_t { guest = 0, user = 1, admin = 2 };

struct simple_point {
  int32_t x{};
  int32_t y{};
  bool operator==(const simple_point&) const = default;
};

struct nested_config {
  std::string host{};
  uint16_t port{};
  bool tls{};
  std::vector<std::string> tags{};
  std::optional<std::string> note{};
  role access{role::guest};
  simple_point coords{};
  bool operator==(const nested_config&) const = default;
};

struct binary_packet {
  uint32_t seq{};
  std::vector<std::byte> payload{};
  std::array<std::byte, 4> digest{};
  std::string raw_secret{};
  std::string label{};
  bool operator==(const binary_packet&) const = default;
};

struct zero_copy_packet {
  std::string_view tag{};
  std::span<const std::byte> body{};
};

struct required_record {
  int32_t id{};
  std::string name{};
  std::optional<int32_t> score{};
};

struct full_containers {
  std::optional<int32_t> opt_some{};
  std::optional<int32_t> opt_none{};
  std::unique_ptr<int32_t> uptr{};
  std::unique_ptr<int32_t> uptr_null{};
  std::shared_ptr<std::string> sptr{};
  std::deque<int32_t> deq{};
  std::list<std::string> lst{};
  std::set<int32_t> st{};
  std::map<std::string, int32_t> mp{};
  std::map<int32_t, std::string> imp{};
  std::unordered_map<std::string, int32_t> ump{};
  std::array<double, 3> arr{};
  std::tuple<int32_t, std::string, bool> tup{};
  std::pair<std::string, int32_t> pr{};
  std::variant<std::monostate, int32_t, std::string, simple_point> var{};
  role r{role::user};
};

struct recursive_node {
  int32_t val{};
  std::unique_ptr<recursive_node> next{};
};

struct custom_point {
  int32_t x{};
  int32_t y{};
  bool operator==(const custom_point&) const = default;
};

struct tagged_ts {
  int64_t epoch{};
  bool operator==(const tagged_ts&) const = default;
};

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
struct valueless_box {
  int32_t x{0};
  valueless_box() = default;
  explicit valueless_box(int32_t v) : x(v) {
    if (v < 0) throw std::runtime_error("boom");
  }
  valueless_box(const valueless_box&) = default;
  valueless_box(valueless_box&& o) noexcept(false) : x(o.x) {}
  valueless_box& operator=(const valueless_box&) = default;
  valueless_box& operator=(valueless_box&&) noexcept(false) = default;
};
#endif

}  // namespace cbor_test

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
template <>
struct refl::meta_config<cbor_test::valueless_box> {
  static constexpr auto fields =
      std::make_tuple(refl::field<&cbor_test::valueless_box::x>());
};
#endif

template <>
struct refl::meta_config<cbor_test::binary_packet> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&cbor_test::binary_packet::seq>(),
      refl::field<&cbor_test::binary_packet::payload>(),
      refl::field<&cbor_test::binary_packet::digest>(),
      refl::field<&cbor_test::binary_packet::raw_secret>(iguana::binary),
      refl::field<&cbor_test::binary_packet::label>(refl::alias<"lbl">));
};

template <>
struct refl::meta_config<cbor_test::required_record> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&cbor_test::required_record::id>(refl::required),
      refl::field<&cbor_test::required_record::name>(refl::required),
      refl::field<&cbor_test::required_record::score>());
};

template <>
struct iguana::custom_codec<cbor_test::custom_point, iguana::cbor::format> {
  template <typename Sink>
  static iguana::expected<void, iguana::error> write(
      const cbor_test::custom_point& v, Sink& sink,
      const iguana::cbor::write_options&) {
    iguana::cbor::detail::write_int(sink, v.x);
    iguana::cbor::detail::write_int(sink, v.y);
    return {};
  }

  template <typename Cursor>
  static iguana::expected<void, iguana::error> read(
      cbor_test::custom_point& v, Cursor& cur,
      const iguana::cbor::read_options& opts) {
    if (auto rx = iguana::cbor::detail::read_int_checked(cur, v.x, opts.max_depth);
        !rx) {
      return rx;
    }
    return iguana::cbor::detail::read_int_checked(cur, v.y, opts.max_depth);
  }
};

template <>
struct iguana::custom_codec<cbor_test::tagged_ts, iguana::cbor::format> {
  template <typename Sink>
  static iguana::expected<void, iguana::error> write(
      const cbor_test::tagged_ts& v, Sink& sink,
      const iguana::cbor::write_options&) {
    iguana::cbor::detail::write_head(sink, 6u, 1u);
    iguana::cbor::detail::write_int(sink, v.epoch);
    return {};
  }

  template <typename Cursor>
  static iguana::expected<void, iguana::error> read(
      cbor_test::tagged_ts& v, Cursor& cur,
      const iguana::cbor::read_options& opts) {
    auto h = iguana::cbor::detail::read_head(cur);
    if (!h) {
      return iguana::unexpected<iguana::error>(h.error());
    }
    if (h->major != 6u || h->arg != 1u) {
      return cur.make_err(iguana::errc::type_mismatch,
                          "expected CBOR tag 1 for tagged_ts");
    }
    return iguana::cbor::detail::read_int_checked(cur, v.epoch, opts.max_depth);
  }
};

namespace {

std::string bytes(std::initializer_list<uint8_t> il) {
  std::string out;
  out.reserve(il.size());
  for (uint8_t b : il) {
    out.push_back(static_cast<char>(b));
  }
  return out;
}

template <typename T>
std::string must_pack(const T& v, const iguana::cbor::write_options& opts = {}) {
  auto r = iguana::to_cbor(v, opts);
  REQUIRE(r.has_value());
  return std::move(*r);
}

template <typename T>
T must_unpack(std::string_view data,
              const iguana::cbor::read_options& opts = {}) {
  auto r = iguana::from_cbor<T>(data, opts);
  REQUIRE(r.has_value());
  return std::move(*r);
}

}  // namespace

TEST_CASE("cbor RFC 8949 Appendix A integer, simple and float16 vectors") {
  // Unsigned integers
  CHECK(must_pack(uint64_t{0}) == bytes({0x00}));
  CHECK(must_pack(uint64_t{23}) == bytes({0x17}));
  CHECK(must_pack(uint64_t{24}) == bytes({0x18, 0x18}));
  CHECK(must_pack(uint64_t{1000}) == bytes({0x19, 0x03, 0xE8}));
  CHECK(must_pack(uint64_t{1000000}) ==
        bytes({0x1A, 0x00, 0x0F, 0x42, 0x40}));
  CHECK(must_pack(std::numeric_limits<uint64_t>::max()) ==
        bytes({0x1B, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}));
  CHECK(must_unpack<uint64_t>(bytes(
            {0x1B, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF})) ==
        std::numeric_limits<uint64_t>::max());

  // Negative integers
  CHECK(must_pack(int64_t{-1}) == bytes({0x20}));
  CHECK(must_pack(int64_t{-10}) == bytes({0x29}));
  CHECK(must_pack(int64_t{-100}) == bytes({0x38, 0x63}));
  CHECK(must_pack(int64_t{-1000}) == bytes({0x39, 0x03, 0xE7}));
  CHECK(must_pack(std::numeric_limits<int64_t>::min()) ==
        bytes({0x3B, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}));
  CHECK(must_unpack<int64_t>(bytes(
            {0x3B, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF})) ==
        std::numeric_limits<int64_t>::min());

  // Simple values: false, true, null, undefined
  CHECK(must_pack(false) == bytes({0xF4}));
  CHECK(must_pack(true) == bytes({0xF5}));
  CHECK(must_pack(nullptr) == bytes({0xF6}));
  CHECK(must_unpack<bool>(bytes({0xF4})) == false);
  CHECK(must_unpack<bool>(bytes({0xF5})) == true);
  CHECK(!must_unpack<std::optional<int>>(bytes({0xF6})).has_value());
  CHECK(!must_unpack<std::optional<int>>(bytes({0xF7})).has_value());

  // RFC 8949 Appendix A IEEE 754 binary16 decoding
  {
    const double pzero = must_unpack<double>(bytes({0xF9, 0x00, 0x00}));
    CHECK(pzero == 0.0);
    CHECK(!std::signbit(pzero));

    const double nzero = must_unpack<double>(bytes({0xF9, 0x80, 0x00}));
    CHECK(nzero == 0.0);
    CHECK(std::signbit(nzero));

    CHECK(must_unpack<double>(bytes({0xF9, 0x3C, 0x00})) ==
          doctest::Approx(1.0));
    CHECK(must_unpack<double>(bytes({0xF9, 0x3E, 0x00})) ==
          doctest::Approx(1.5));
    CHECK(must_unpack<double>(bytes({0xF9, 0x7B, 0xFF})) ==
          doctest::Approx(65504.0));
    // Subnormal min: 2^-24 = 5.960464477539063e-8
    CHECK(must_unpack<double>(bytes({0xF9, 0x00, 0x01})) ==
          doctest::Approx(5.960464477539063e-8).epsilon(1e-12));
    // Smallest normal: 2^-14 = 0.00006103515625
    CHECK(must_unpack<double>(bytes({0xF9, 0x04, 0x00})) ==
          doctest::Approx(0.00006103515625).epsilon(1e-12));

    const double pinf = must_unpack<double>(bytes({0xF9, 0x7C, 0x00}));
    CHECK(std::isinf(pinf));
    CHECK(!std::signbit(pinf));

    const double ninf = must_unpack<double>(bytes({0xF9, 0xFC, 0x00}));
    CHECK(std::isinf(ninf));
    CHECK(std::signbit(ninf));

    const double nanv = must_unpack<double>(bytes({0xF9, 0x7E, 0x00}));
    CHECK(std::isnan(nanv));
  }

  // Deterministic canonical float shrinking (Section 4.2.1)
  {
    const iguana::cbor::write_options det{.deterministic = true};
    CHECK(must_pack(1.5, det) == bytes({0xF9, 0x3E, 0x00}));
    CHECK(must_pack(-0.0, det) == bytes({0xF9, 0x80, 0x00}));
    CHECK(must_pack(65504.0, det) == bytes({0xF9, 0x7B, 0xFF}));
    CHECK(must_pack(5.9604644775390625e-8, det) == bytes({0xF9, 0x00, 0x01}));
    CHECK(must_pack(0.00006103515625, det) == bytes({0xF9, 0x04, 0x00}));
    CHECK(must_pack(std::numeric_limits<double>::infinity(), det) ==
          bytes({0xF9, 0x7C, 0x00}));
    CHECK(must_pack(-std::numeric_limits<double>::infinity(), det) ==
          bytes({0xF9, 0xFC, 0x00}));
    CHECK(must_pack(std::numeric_limits<double>::quiet_NaN(), det) ==
          bytes({0xF9, 0x7E, 0x00}));
    // 100000.0 fits float32 exactly (0xFA 0x47 0xC3 0x50 0x00), not float16
    CHECK(must_pack(100000.0, det) == bytes({0xFA, 0x47, 0xC3, 0x50, 0x00}));
    // 1.1 requires float64
    auto d11 = must_pack(1.1, det);
    REQUIRE(d11.size() == 9);
    CHECK(static_cast<uint8_t>(d11[0]) == 0xFB);
    CHECK(must_unpack<double>(d11) == doctest::Approx(1.1));
  }
}

TEST_CASE("cbor indefinite-length items and semantic tag skipping") {
  // Indefinite text string: 0x7F "strea" "ming" 0xFF
  {
    std::string wire =
        bytes({0x7F, 0x65, 's', 't', 'r', 'e', 'a', 0x64, 'm', 'i', 'n', 'g',
               0xFF});
    CHECK(must_unpack<std::string>(wire) == "streaming");
    // Zero-copy string_view rejects indefinite text strings
    auto r = iguana::from_cbor<std::string_view>(wire);
    REQUIRE(!r.has_value());
    CHECK(r.error().code == iguana::errc::type_mismatch);
  }

  // Indefinite byte string: 0x5F [0x01, 0x02] [0x03] 0xFF
  {
    std::string wire = bytes({0x5F, 0x42, 0x01, 0x02, 0x41, 0x03, 0xFF});
    std::vector<std::byte> exp{std::byte{0x01}, std::byte{0x02}, std::byte{0x03}};
    CHECK(must_unpack<std::vector<std::byte>>(wire) == exp);

    std::array<std::byte, 3> arr_exp{std::byte{0x01}, std::byte{0x02},
                                     std::byte{0x03}};
    CHECK(must_unpack<std::array<std::byte, 3>>(wire) == arr_exp);
  }

  // Indefinite array and tuple
  {
    std::string wire = bytes({0x9F, 0x01, 0x02, 0x03, 0xFF});
    CHECK(must_unpack<std::vector<int>>(wire) == std::vector<int>{1, 2, 3});
    CHECK(must_unpack<std::array<int, 3>>(wire) == std::array<int, 3>{1, 2, 3});

    std::string tup_wire = bytes({0x9F, 0x07, 0x62, 'o', 'k', 0xF5, 0xFF});
    auto tup = must_unpack<std::tuple<int, std::string, bool>>(tup_wire);
    CHECK(tup == std::tuple<int, std::string, bool>{7, "ok", true});
  }

  // Indefinite map + indefinite struct decoding with indefinite key + unknown skip
  {
    std::string wire;
    wire.push_back(static_cast<char>(0xBF));  // map(*)
    // unknown field with semantic tag + indefinite array value
    wire += bytes({0x63, 'u', 'n', 'k', 0xC0, 0x9F, 0x01, 0x9F, 0x02, 0xFF, 0xFF});
    // key "y" (definite) -> -9
    wire += bytes({0x61, 'y', 0x28});
    // key "x" split as indefinite text string: 0x7F "x" 0xFF -> 42
    wire += bytes({0x7F, 0x61, 'x', 0xFF, 0x18, 0x2A});
    wire.push_back(static_cast<char>(0xFF));

    auto pt = must_unpack<cbor_test::simple_point>(wire);
    CHECK(pt == cbor_test::simple_point{42, -9});
  }

  // Indefinite struct array
  {
    std::string wire = bytes({0x9F, 0x0A, 0x14, 0xFF});
    CHECK(must_unpack<cbor_test::simple_point>(
              wire, {.struct_as_array = true}) ==
          cbor_test::simple_point{10, 20});
  }

  // Semantic tags (Major 6) wrapping strings, ints, structs
  {
    // Tag 0 ("2026-01-01")
    std::string tagged_str = bytes({0xC0}) + must_pack(std::string("2026-01-01"));
    CHECK(must_unpack<std::string>(tagged_str) == "2026-01-01");

    // Chained tags: Tag(1000) Tag(1) -42
    std::string chained = bytes({0xD9, 0x03, 0xE8, 0xC1, 0x38, 0x29});
    CHECK(must_unpack<int>(chained) == -42);

    // Chained tags exceeding max_depth
    std::string deep_tags;
    for (int i = 0; i < 6; ++i) {
      deep_tags.push_back(static_cast<char>(0xC0));
    }
    deep_tags.push_back(0x01);
    auto r = iguana::from_cbor<int>(deep_tags, {.max_depth = 4});
    REQUIRE(!r.has_value());
    CHECK(r.error().code == iguana::errc::max_depth_exceeded);
  }
}

TEST_CASE("cbor binary bytes, zero-copy views, containers and struct modes") {
  // Binary bytes vs vector<uint8_t>
  {
    std::vector<uint8_t> ints{1, 2, 3};
    // Major 4 fixarray(3) [1, 2, 3]
    CHECK(must_pack(ints) == bytes({0x83, 0x01, 0x02, 0x03}));
    CHECK(must_unpack<std::vector<uint8_t>>(must_pack(ints)) == ints);

    cbor_test::binary_packet pkt{};
    pkt.seq = 77;
    pkt.payload = {std::byte{0x01}, std::byte{0xFE}};
    pkt.digest = {std::byte{0x10}, std::byte{0x20}, std::byte{0x30},
                  std::byte{0x40}};
    pkt.raw_secret = std::string("\x00\xff\x7f\x80", 4);
    pkt.label = "cbor-bin";

    auto wire = must_pack(pkt);
    // Check Major 2 byte string headers (0x44 for len 4)
    CHECK(wire.find(bytes({0x44, 0x10, 0x20, 0x30, 0x40})) !=
          std::string::npos);
    CHECK(wire.find(bytes({0x44, 0x00, 0xFF, 0x7F, 0x80})) !=
          std::string::npos);
    CHECK(wire.find("lbl") != std::string::npos);
    CHECK(must_unpack<cbor_test::binary_packet>(wire) == pkt);

    // Zero-copy definite views
    cbor_test::zero_copy_packet zc_in{};
    const std::string tag = "zc-cbor";
    const std::array<std::byte, 3> body{std::byte{0xAA}, std::byte{0xBB},
                                        std::byte{0xCC}};
    zc_in.tag = tag;
    zc_in.body = body;
    auto zc_wire = must_pack(zc_in);
    auto zc_out = must_unpack<cbor_test::zero_copy_packet>(zc_wire);
    CHECK(zc_out.tag == "zc-cbor");
    CHECK(zc_out.tag.data() >= zc_wire.data());
    CHECK(zc_out.body.size() == 3);
    CHECK(zc_out.body[1] == std::byte{0xBB});
    CHECK(reinterpret_cast<const char*>(zc_out.body.data()) >= zc_wire.data());
  }

  // Full C++ containers
  {
    cbor_test::full_containers src{};
    src.opt_some = 88;
    src.opt_none = std::nullopt;
    src.uptr = std::make_unique<int32_t>(321);
    src.sptr = std::make_shared<std::string>("ptr");
    src.deq = {4, 5, 6};
    src.lst = {"a", "bb"};
    src.st = {9, 1, 5};
    src.mp = {{"one", 1}, {"two", 2}};
    src.imp = {{1, "I"}, {2, "II"}};
    src.ump = {{"k", 99}};
    src.arr = {0.5, -1.25, 2.5};
    src.tup = {11, "tup", false};
    src.pr = {"p", 77};
    src.var = cbor_test::simple_point{3, -4};
    src.r = cbor_test::role::admin;

    auto wire = must_pack(src);
    auto dst = must_unpack<cbor_test::full_containers>(wire);
    CHECK(dst.opt_some == 88);
    CHECK(!dst.opt_none.has_value());
    REQUIRE(dst.uptr != nullptr);
    CHECK(*dst.uptr == 321);
    CHECK(dst.uptr_null == nullptr);
    REQUIRE(dst.sptr != nullptr);
    CHECK(*dst.sptr == "ptr");
    CHECK(dst.deq == src.deq);
    CHECK(dst.lst == src.lst);
    CHECK(dst.st == src.st);
    CHECK(dst.mp == src.mp);
    CHECK(dst.imp == src.imp);
    CHECK(dst.ump == src.ump);
    CHECK(dst.arr == src.arr);
    CHECK(dst.tup == src.tup);
    CHECK(dst.pr == src.pr);
    REQUIRE(std::holds_alternative<cbor_test::simple_point>(dst.var));
    CHECK(std::get<cbor_test::simple_point>(dst.var) ==
          cbor_test::simple_point{3, -4});
    CHECK(dst.r == cbor_test::role::admin);

    // variant std::monostate matching null
    src.var = std::monostate{};
    auto wire_mono = must_pack(src);
    auto dst_mono = must_unpack<cbor_test::full_containers>(wire_mono);
    CHECK(std::holds_alternative<std::monostate>(dst_mono.var));

    // enum integer mode
    auto enum_wire =
        must_pack(cbor_test::role::admin, {.write_enum_as_string = false});
    CHECK(enum_wire == bytes({0x02}));
    CHECK(must_unpack<cbor_test::role>(enum_wire) == cbor_test::role::admin);
  }

  // Struct Map & Array modes + generic serialize/deserialize + custom_codec
  {
    cbor_test::nested_config cfg{
        .host = "cbor.local",
        .port = 5683,
        .tls = false,
        .tags = {"coap", "iot"},
        .note = "sensor",
        .access = cbor_test::role::user,
        .coords = {5, 6},
    };
    auto map_wire = must_pack(cfg);
    auto arr_wire = must_pack(cfg, {.struct_as_array = true});
    CHECK(arr_wire.size() < map_wire.size());
    CHECK(must_unpack<cbor_test::nested_config>(map_wire) == cfg);
    CHECK(must_unpack<cbor_test::nested_config>(arr_wire,
                                                {.struct_as_array = true}) ==
          cfg);

    cbor_test::custom_point cp{13, -27};
    auto res = iguana::serialize<iguana::cbor::format>(cp)
                   .and_then([](const std::string& buf) {
                     return iguana::deserialize<iguana::cbor::format,
                                                cbor_test::custom_point>(buf);
                   });
    REQUIRE(res.has_value());
    CHECK(*res == cp);
  }
}

TEST_CASE("cbor error handling and malformed inputs") {
  // Invalid CBOR header: ai=28,29,30; ai=31 on Major 0/1/6; simple < 32
  for (uint8_t bad_byte : {uint8_t{0x1C}, uint8_t{0x1D}, uint8_t{0x1E},
                           uint8_t{0x1F}, uint8_t{0x3F}, uint8_t{0xDF}}) {
    auto r = iguana::from_cbor<int>(bytes({bad_byte}));
    REQUIRE(!r.has_value());
    CHECK(r.error().code == iguana::errc::invalid_cbor_header);
  }
  {
    // Two-byte simple value < 32 (0xF8 0x15)
    auto r = iguana::from_cbor<bool>(bytes({0xF8, 0x15}));
    REQUIRE(!r.has_value());
    CHECK(r.error().code == iguana::errc::invalid_cbor_header);
  }
  {
    // Nested indefinite chunk inside indefinite string
    auto r = iguana::from_cbor<std::string>(bytes({0x7F, 0x7F, 0xFF, 0xFF}));
    REQUIRE(!r.has_value());
    CHECK(r.error().code == iguana::errc::invalid_cbor_header);
  }

  // Invalid CBOR break code 0xFF
  {
    auto r_top = iguana::from_cbor<int>(bytes({0xFF}));
    REQUIRE(!r_top.has_value());
    CHECK(r_top.error().code == iguana::errc::invalid_cbor_break);

    // 0xFF where map value is expected
    auto r_kv = iguana::from_cbor<std::map<std::string, int>>(
        bytes({0xBF, 0x61, 'a', 0xFF}));
    REQUIRE(!r_kv.has_value());
    CHECK(r_kv.error().code == iguana::errc::invalid_cbor_break);

    // 0xFF inside definite array
    auto r_def = iguana::from_cbor<std::vector<int>>(bytes({0x82, 0x01, 0xFF}));
    REQUIRE(!r_def.has_value());
    CHECK(r_def.error().code == iguana::errc::invalid_cbor_break);
  }

  // Integer range errors & -2^64 Major 1 underflow (arg == UINT64_MAX)
  {
    auto r_neg_u = iguana::from_cbor<uint64_t>(bytes({0x20}));
    REQUIRE(!r_neg_u.has_value());
    CHECK(r_neg_u.error().code == iguana::errc::number_out_of_range);

    // -2^64: Major 1, arg = 0xFFFFFFFFFFFFFFFF -> underflows int64_t cleanly
    auto r_under = iguana::from_cbor<int64_t>(
        bytes({0x3B, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}));
    REQUIRE(!r_under.has_value());
    CHECK(r_under.error().code == iguana::errc::number_out_of_range);

    auto r_ov_i8 = iguana::from_cbor<int8_t>(bytes({0x18, 0x80}));
    REQUIRE(!r_ov_i8.has_value());
    CHECK(r_ov_i8.error().code == iguana::errc::number_out_of_range);
  }

  // OOM forged lengths & truncated payloads
  {
    auto r_oom_arr = iguana::from_cbor<std::vector<int>>(
        bytes({0x9A, 0x7F, 0xFF, 0xFF, 0xFF}));
    REQUIRE(!r_oom_arr.has_value());
    CHECK(r_oom_arr.error().code == iguana::errc::truncated_data);

    auto r_oom_map = iguana::from_cbor<std::map<std::string, int>>(
        bytes({0xBA, 0x10, 0x00, 0x00, 0x00}));
    REQUIRE(!r_oom_map.has_value());
    CHECK(r_oom_map.error().code == iguana::errc::truncated_data);

    auto r_trunc_str = iguana::from_cbor<std::string>(bytes({0x65, 'a', 'b'}));
    REQUIRE(!r_trunc_str.has_value());
    CHECK(r_trunc_str.error().code == iguana::errc::truncated_data);
  }

  // Required field, unknown field, max_depth, trailing bytes
  {
    std::map<std::string, int> only_id{{"id", 1}};
    auto r_req =
        iguana::from_cbor<cbor_test::required_record>(must_pack(only_id));
    REQUIRE(!r_req.has_value());
    CHECK(r_req.error().code == iguana::errc::missing_required_field);

    auto r_unk = iguana::from_cbor<cbor_test::simple_point>(
        bytes({0xA1, 0x61, 'z', 0x01}), {.allow_unknown_fields = false});
    REQUIRE(!r_unk.has_value());
    CHECK(r_unk.error().code == iguana::errc::unknown_field);

    auto head = std::make_unique<cbor_test::recursive_node>();
    auto* cur = head.get();
    for (int i = 0; i < 6; ++i) {
      cur->val = i;
      cur->next = std::make_unique<cbor_test::recursive_node>();
      cur = cur->next.get();
    }
    auto r_depth =
        iguana::from_cbor<std::unique_ptr<cbor_test::recursive_node>>(
            must_pack(head), {.max_depth = 3});
    REQUIRE(!r_depth.has_value());
    CHECK(r_depth.error().code == iguana::errc::max_depth_exceeded);

    auto r_trail = iguana::from_cbor<int>(bytes({0x01, 0x02}));
    REQUIRE(!r_trail.has_value());
    CHECK(r_trail.error().code == iguana::errc::trailing_characters);
  }
}

TEST_CASE("cbor vector<bool> roundtrip") {
  const std::vector<bool> src{true, false, true};
  auto wire = iguana::to_cbor(src);
  REQUIRE(wire.has_value());
  auto back = iguana::from_cbor<std::vector<bool>>(*wire);
  REQUIRE(back.has_value());
  CHECK(*back == src);
}

TEST_CASE("cbor variant fatal error preservation and valueless handling") {
  std::variant<int, std::string> v;
  auto res = iguana::from_cbor(v, bytes({0x1C}));
  REQUIRE(!res.has_value());
  CHECK(res.error().code == iguana::errc::invalid_cbor_header);

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
  std::variant<int32_t, cbor_test::valueless_box> valueless(1);
  try {
    valueless.emplace<1>(-1);
  }
  catch (const std::runtime_error&) {
  }
  REQUIRE(valueless.valueless_by_exception());
  auto wres = iguana::to_cbor(valueless);
  REQUIRE(!wres.has_value());
  CHECK(wres.error().code == iguana::errc::invalid_argument);
#endif
}

TEST_CASE("cbor RFC 8949 deterministic map and struct key ordering") {
  struct canon_keys {
    int bb;
    int a;
    int aa;
    int z;
    bool operator==(const canon_keys&) const = default;
  };
  canon_keys src{1, 2, 3, 4};
  auto s_wire = iguana::to_cbor(src, {.deterministic = true});
  REQUIRE(s_wire.has_value());
  const std::string expected_str_map =
      bytes({0xA4, 0x61, 'a', 0x02, 0x61, 'z', 0x04, 0x62, 'a', 'a', 0x03,
             0x62, 'b', 'b', 0x01});
  CHECK(*s_wire == expected_str_map);
  auto s_back = iguana::from_cbor<canon_keys>(*s_wire);
  REQUIRE(s_back.has_value());
  CHECK(*s_back == src);

  std::map<std::string, int> ord_map{{"bb", 1}, {"a", 2}, {"aa", 3}, {"z", 4}};
  std::unordered_map<std::string, int> unord_map{
      {"bb", 1}, {"a", 2}, {"aa", 3}, {"z", 4}};
  auto m1 = iguana::to_cbor(ord_map, {.deterministic = true});
  auto m2 = iguana::to_cbor(unord_map, {.deterministic = true});
  REQUIRE(m1.has_value());
  REQUIRE(m2.has_value());
  CHECK(*m1 == expected_str_map);
  CHECK(*m2 == expected_str_map);

  std::map<int, int> int_map{{-2, 1}, {-1, 2}, {0, 3}, {10, 4}, {100, 5}};
  auto im_wire = iguana::to_cbor(int_map, {.deterministic = true});
  REQUIRE(im_wire.has_value());
  CHECK(*im_wire ==
        bytes({0xA5, 0x00, 0x03, 0x0A, 0x04, 0x18, 0x64, 0x05, 0x20, 0x02,
               0x21, 0x01}));
}

TEST_CASE("cbor custom_codec tag preservation, fixed span, and capped reserve") {
  // custom_codec observes Tag 1
  cbor_test::tagged_ts ts{1700000000};
  auto ts_wire = iguana::to_cbor(ts);
  REQUIRE(ts_wire.has_value());
  CHECK(static_cast<uint8_t>((*ts_wire)[0]) == 0xC1u);
  auto ts_back = iguana::from_cbor<cbor_test::tagged_ts>(*ts_wire);
  REQUIRE(ts_back.has_value());
  CHECK(*ts_back == ts);
  auto untagged_err =
      iguana::from_cbor<cbor_test::tagged_ts>(bytes({0x01}));
  REQUIRE(!untagged_err.has_value());
  CHECK(untagged_err.error().code == iguana::errc::type_mismatch);

  // Top-level fixed-extent std::span<const std::byte, 4>
  const std::array<std::byte, 4> raw4{std::byte{0xDE}, std::byte{0xAD},
                                      std::byte{0xBE}, std::byte{0xEF}};
  std::span<const std::byte, 4> sp4(raw4);
  auto sp_wire = iguana::to_cbor(sp4);
  REQUIRE(sp_wire.has_value());
  std::array<std::byte, 4> dummy{};
  std::span<const std::byte, 4> sp_dst(dummy);
  REQUIRE(iguana::from_cbor(sp_dst, *sp_wire).has_value());
  CHECK(sp_dst[0] == std::byte{0xDE});
  CHECK(sp_dst[3] == std::byte{0xEF});

  auto sp_bad = iguana::from_cbor(sp_dst, bytes({0x42, 0x01, 0x02}));
  REQUIRE(!sp_bad.has_value());
  CHECK(sp_bad.error().code == iguana::errc::type_mismatch);

  // Capped initial reserve prevents OOM on large value_type forged counts
  struct BigStruct {
    std::array<uint8_t, 4096> pad{};
  };
  std::string forged_big = bytes({0x9A, 0x00, 0x0F, 0x42, 0x40});
  forged_big.append(1000000u, '\0');
  std::vector<BigStruct> big_vec;
  auto oom_guard = iguana::from_cbor(big_vec, forged_big);
  REQUIRE(!oom_guard.has_value());
  CHECK(oom_guard.error().code == iguana::errc::type_mismatch);
}
