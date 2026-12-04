#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <array>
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

#include "iguana/msgpack.hpp"

namespace msgpack_test {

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
  std::variant<int32_t, std::string, simple_point> var{};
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

}  // namespace msgpack_test

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
template <>
struct refl::meta_config<msgpack_test::valueless_box> {
  static constexpr auto fields =
      std::make_tuple(refl::field<&msgpack_test::valueless_box::x>());
};
#endif

template <>
struct refl::meta_config<msgpack_test::binary_packet> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&msgpack_test::binary_packet::seq>(),
      refl::field<&msgpack_test::binary_packet::payload>(),
      refl::field<&msgpack_test::binary_packet::digest>(),
      refl::field<&msgpack_test::binary_packet::raw_secret>(iguana::binary),
      refl::field<&msgpack_test::binary_packet::label>(refl::alias<"lbl">));
};

template <>
struct refl::meta_config<msgpack_test::required_record> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&msgpack_test::required_record::id>(refl::required),
      refl::field<&msgpack_test::required_record::name>(refl::required),
      refl::field<&msgpack_test::required_record::score>());
};

template <>
struct iguana::custom_codec<msgpack_test::custom_point, iguana::msgpack::format> {
  template <typename Sink>
  static iguana::expected<void, iguana::error> write(
      const msgpack_test::custom_point& v, Sink& sink,
      const iguana::msgpack::write_options&) {
    iguana::msgpack::detail::write_uint(sink, static_cast<uint64_t>(v.x));
    iguana::msgpack::detail::write_uint(sink, static_cast<uint64_t>(v.y));
    return {};
  }

  template <typename Cursor>
  static iguana::expected<void, iguana::error> read(
      msgpack_test::custom_point& v, Cursor& cur,
      const iguana::msgpack::read_options&) {
    if (auto rx = iguana::msgpack::detail::read_int_checked(cur, v.x); !rx) {
      return rx;
    }
    return iguana::msgpack::detail::read_int_checked(cur, v.y);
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
std::string must_pack(const T& v,
                      const iguana::msgpack::write_options& opts = {}) {
  auto r = iguana::to_msgpack(v, opts);
  REQUIRE(r.has_value());
  return std::move(*r);
}

template <typename T>
T must_unpack(std::string_view data,
              const iguana::msgpack::read_options& opts = {}) {
  auto r = iguana::from_msgpack<T>(data, opts);
  REQUIRE(r.has_value());
  return std::move(*r);
}

}  // namespace

TEST_CASE("msgpack canonical wire vectors for primitives") {
  // nil & bool
  CHECK(must_pack(nullptr) == bytes({0xC0}));
  CHECK(must_pack(std::optional<int>{}) == bytes({0xC0}));
  CHECK(must_pack(false) == bytes({0xC2}));
  CHECK(must_pack(true) == bytes({0xC3}));
  CHECK(must_unpack<bool>(bytes({0xC2})) == false);
  CHECK(must_unpack<bool>(bytes({0xC3})) == true);

  // positive fixint [0..127]
  CHECK(must_pack(0) == bytes({0x00}));
  CHECK(must_pack(127) == bytes({0x7F}));
  CHECK(must_pack(uint64_t{42}) == bytes({0x2A}));

  // negative fixint [-32..-1]
  CHECK(must_pack(-1) == bytes({0xFF}));
  CHECK(must_pack(-32) == bytes({0xE0}));
  CHECK(must_unpack<int8_t>(bytes({0xE0})) == -32);
  CHECK(must_unpack<int8_t>(bytes({0xFF})) == -1);

  // uint8 / uint16 / uint32 / uint64
  CHECK(must_pack(uint32_t{128}) == bytes({0xCC, 0x80}));
  CHECK(must_pack(uint32_t{255}) == bytes({0xCC, 0xFF}));
  CHECK(must_pack(uint32_t{256}) == bytes({0xCD, 0x01, 0x00}));
  CHECK(must_pack(uint32_t{65535}) == bytes({0xCD, 0xFF, 0xFF}));
  CHECK(must_pack(uint32_t{65536}) == bytes({0xCE, 0x00, 0x01, 0x00, 0x00}));
  CHECK(must_pack(uint64_t{0x0102030405060708ULL}) ==
        bytes({0xCF, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08}));

  // int8 / int16 / int32 / int64
  CHECK(must_pack(-33) == bytes({0xD0, 0xDF}));
  CHECK(must_pack(-128) == bytes({0xD0, 0x80}));
  CHECK(must_pack(-129) == bytes({0xD1, 0xFF, 0x7F}));
  CHECK(must_pack(int32_t{-32769}) == bytes({0xD2, 0xFF, 0xFF, 0x7F, 0xFF}));
  CHECK(must_pack(std::numeric_limits<int64_t>::min()) ==
        bytes({0xD3, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}));

  CHECK(must_unpack<int64_t>(must_pack(std::numeric_limits<int64_t>::min())) ==
        std::numeric_limits<int64_t>::min());
  CHECK(must_unpack<uint64_t>(must_pack(std::numeric_limits<uint64_t>::max())) ==
        std::numeric_limits<uint64_t>::max());

  // Non-canonical width decoding compatibility
  CHECK(must_unpack<int64_t>(bytes({0xCD, 0x00, 0x05})) == 5);
  CHECK(must_unpack<int32_t>(bytes({0xD3, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                    0xFF, 0xFE})) == -2);

  // float32 & float64
  CHECK(must_pack(1.5f) == bytes({0xCA, 0x3F, 0xC0, 0x00, 0x00}));
  CHECK(must_pack(1.5) ==
        bytes({0xCB, 0x3F, 0xF8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}));
  CHECK(must_unpack<double>(bytes({0xCA, 0x3F, 0xC0, 0x00, 0x00})) ==
        doctest::Approx(1.5));
  CHECK(must_unpack<float>(bytes({0xCA, 0x3F, 0xC0, 0x00, 0x00})) ==
        doctest::Approx(1.5f));
  CHECK(must_unpack<double>(bytes({0x2A})) == doctest::Approx(42.0));
}

TEST_CASE("msgpack strings, binary bytes, arrays and maps wire layout") {
  // fixstr, str8, str16
  CHECK(must_pack(std::string("abc")) == bytes({0xA3, 'a', 'b', 'c'}));

  std::string s32(32, 'z');
  auto p_s32 = must_pack(s32);
  REQUIRE(p_s32.size() == 34);
  CHECK(static_cast<uint8_t>(p_s32[0]) == 0xD9);
  CHECK(static_cast<uint8_t>(p_s32[1]) == 32);
  CHECK(must_unpack<std::string>(p_s32) == s32);

  std::string s300(300, 'q');
  auto p_s300 = must_pack(s300);
  REQUIRE(p_s300.size() == 303);
  CHECK(static_cast<uint8_t>(p_s300[0]) == 0xDA);
  CHECK(static_cast<uint8_t>(p_s300[1]) == 0x01);
  CHECK(static_cast<uint8_t>(p_s300[2]) == 0x2C);
  CHECK(must_unpack<std::string>(p_s300) == s300);

  // bin8, bin16
  std::vector<std::byte> b3{std::byte{0xDE}, std::byte{0xAD}, std::byte{0x01}};
  CHECK(must_pack(b3) == bytes({0xC4, 0x03, 0xDE, 0xAD, 0x01}));
  CHECK(must_unpack<std::vector<std::byte>>(must_pack(b3)) == b3);

  std::vector<std::byte> b300(300, std::byte{0x5A});
  auto p_b300 = must_pack(b300);
  REQUIRE(p_b300.size() == 303);
  CHECK(static_cast<uint8_t>(p_b300[0]) == 0xC5);
  CHECK(static_cast<uint8_t>(p_b300[1]) == 0x01);
  CHECK(static_cast<uint8_t>(p_b300[2]) == 0x2C);
  CHECK(must_unpack<std::vector<std::byte>>(p_b300) == b300);

  // std::vector<uint8_t> stays array of integers (consistent with JSON/YAML)
  std::vector<uint8_t> uvec{1, 2, 3};
  CHECK(must_pack(uvec) == bytes({0x93, 0x01, 0x02, 0x03}));
  CHECK(must_unpack<std::vector<uint8_t>>(must_pack(uvec)) == uvec);

  // array16 (> 15 elems)
  std::vector<int> a16(16, 7);
  auto p_a16 = must_pack(a16);
  REQUIRE(p_a16.size() == 19);
  CHECK(static_cast<uint8_t>(p_a16[0]) == 0xDC);
  CHECK(static_cast<uint8_t>(p_a16[1]) == 0x00);
  CHECK(static_cast<uint8_t>(p_a16[2]) == 0x10);
  CHECK(must_unpack<std::vector<int>>(p_a16) == a16);

  // fixmap vs map16
  std::map<std::string, int> m2{{"a", 1}, {"b", 2}};
  auto p_m2 = must_pack(m2);
  CHECK(static_cast<uint8_t>(p_m2[0]) == 0x82);
  CHECK(must_unpack<std::map<std::string, int>>(p_m2) == m2);

  std::map<int, int> m16;
  for (int i = 0; i < 16; ++i) m16[i] = i * 2;
  auto p_m16 = must_pack(m16);
  CHECK(static_cast<uint8_t>(p_m16[0]) == 0xDE);
  CHECK(must_unpack<std::map<int, int>>(p_m16) == m16);
}

TEST_CASE("msgpack binary attribute and zero-copy views") {
  msgpack_test::binary_packet in{};
  in.seq = 99;
  in.payload = {std::byte{0x01}, std::byte{0xFF}, std::byte{0x00}};
  in.digest = {std::byte{0xAA}, std::byte{0xBB}, std::byte{0xCC},
               std::byte{0xDD}};
  in.raw_secret = std::string("\x00\x01\xfe\xff", 4);
  in.label = "pkt";

  auto wire = must_pack(in);
  // Check that digest (array<byte,4>) and raw_secret (iguana::binary) serialized as bin8 (0xC4)
  CHECK(wire.find(bytes({0xC4, 0x04, 0xAA, 0xBB, 0xCC, 0xDD})) !=
        std::string::npos);
  CHECK(wire.find(bytes({0xC4, 0x04, 0x00, 0x01, 0xFE, 0xFF})) !=
        std::string::npos);
  CHECK(wire.find("lbl") != std::string::npos);

  auto out = must_unpack<msgpack_test::binary_packet>(wire);
  CHECK(out == in);

  // Zero-copy std::string_view and std::span<const std::byte>
  msgpack_test::zero_copy_packet zc_in{};
  const std::string tag_buf = "zero-copy-tag";
  const std::array<std::byte, 3> body_buf{std::byte{0x11}, std::byte{0x22},
                                          std::byte{0x33}};
  zc_in.tag = tag_buf;
  zc_in.body = body_buf;

  auto zc_wire = must_pack(zc_in);
  auto zc_out = must_unpack<msgpack_test::zero_copy_packet>(zc_wire);
  CHECK(zc_out.tag == "zero-copy-tag");
  CHECK(zc_out.tag.data() >= zc_wire.data());
  CHECK(zc_out.tag.data() < zc_wire.data() + zc_wire.size());
  REQUIRE(zc_out.body.size() == 3);
  CHECK(zc_out.body[0] == std::byte{0x11});
  CHECK(zc_out.body[2] == std::byte{0x33});
  CHECK(reinterpret_cast<const char*>(zc_out.body.data()) >= zc_wire.data());
}

TEST_CASE("msgpack full containers and enum modes roundtrip") {
  msgpack_test::full_containers src{};
  src.opt_some = 77;
  src.opt_none = std::nullopt;
  src.uptr = std::make_unique<int32_t>(555);
  src.sptr = std::make_shared<std::string>("shared");
  src.deq = {10, 20, 30};
  src.lst = {"x", "y"};
  src.st = {3, 1, 2};
  src.mp = {{"k1", 1}, {"k2", 2}};
  src.imp = {{10, "ten"}, {20, "twenty"}};
  src.ump = {{"u1", 9}, {"u2", 8}};
  src.arr = {1.25, -2.5, 3.75};
  src.tup = {42, "tup", true};
  src.pr = {"pair", -99};
  src.var = msgpack_test::simple_point{8, -9};
  src.r = msgpack_test::role::admin;

  auto wire = must_pack(src);
  auto dst = must_unpack<msgpack_test::full_containers>(wire);

  CHECK(dst.opt_some == src.opt_some);
  CHECK(!dst.opt_none.has_value());
  REQUIRE(dst.uptr != nullptr);
  CHECK(*dst.uptr == 555);
  CHECK(dst.uptr_null == nullptr);
  REQUIRE(dst.sptr != nullptr);
  CHECK(*dst.sptr == "shared");
  CHECK(dst.deq == src.deq);
  CHECK(dst.lst == src.lst);
  CHECK(dst.st == src.st);
  CHECK(dst.mp == src.mp);
  CHECK(dst.imp == src.imp);
  CHECK(dst.ump == src.ump);
  CHECK(dst.arr == src.arr);
  CHECK(dst.tup == src.tup);
  CHECK(dst.pr == src.pr);
  REQUIRE(std::holds_alternative<msgpack_test::simple_point>(dst.var));
  CHECK(std::get<msgpack_test::simple_point>(dst.var) ==
        msgpack_test::simple_point{8, -9});
  CHECK(dst.r == msgpack_test::role::admin);

  // Integer enum mode
  auto enum_int_wire =
      must_pack(msgpack_test::role::admin, {.write_enum_as_string = false});
  CHECK(enum_int_wire == bytes({0x02}));
  CHECK(must_unpack<msgpack_test::role>(enum_int_wire) ==
        msgpack_test::role::admin);
}

TEST_CASE("msgpack struct map mode, shuffled keys, unknown skipping incl ext") {
  msgpack_test::nested_config cfg{
      .host = "db.internal",
      .port = 5432,
      .tls = true,
      .tags = {"prod", "primary"},
      .note = "ok",
      .access = msgpack_test::role::user,
      .coords = {12, -34},
  };

  auto packed = must_pack(cfg);
  auto decoded = must_unpack<msgpack_test::nested_config>(packed);
  CHECK(decoded == cfg);

  // Hand-crafted shuffled map with unknown fields of every ext/container kind:
  // fixext1 (0xD4), fixext2 (0xD5), fixext4 (0xD6), fixext8 (0xD7),
  // fixext16 (0xD8), ext8 (0xC7), ext16 (0xC8), ext32 (0xC9), nested map/arr
  std::string raw;
  // map of 10 entries: 0x8A
  raw.push_back(static_cast<char>(0x8A));
  // 1. "unk_f1": fixext1 type=1 data=0xAB
  raw += must_pack(std::string("unk_f1")) + bytes({0xD4, 0x01, 0xAB});
  // 2. "unk_f2": fixext2
  raw += must_pack(std::string("unk_f2")) + bytes({0xD5, 0x02, 0x01, 0x02});
  // 3. "unk_f4": fixext4
  raw += must_pack(std::string("unk_f4")) +
         bytes({0xD6, 0x03, 1, 2, 3, 4});
  // 4. "unk_f8": fixext8
  raw += must_pack(std::string("unk_f8")) +
         bytes({0xD7, 0x04, 1, 2, 3, 4, 5, 6, 7, 8});
  // 5. "unk_f16": fixext16
  raw += must_pack(std::string("unk_f16")) + bytes({0xD8, 0x05}) +
         std::string(16, 'e');
  // 6. "unk_e8": ext8 len=3
  raw += must_pack(std::string("unk_e8")) + bytes({0xC7, 0x03, 0x06, 1, 2, 3});
  // 7. "unk_e16": ext16 len=2
  raw += must_pack(std::string("unk_e16")) +
         bytes({0xC8, 0x00, 0x02, 0x07, 9, 8});
  // 8. "unk_e32": ext32 len=1
  raw += must_pack(std::string("unk_e32")) +
         bytes({0xC9, 0x00, 0x00, 0x00, 0x01, 0x08, 0x77});
  // 9. "y": -55 (shuffled before "x")
  raw += must_pack(std::string("y")) + must_pack(-55);
  // 10. "x": 123
  raw += must_pack(std::string("x")) + must_pack(123);

  auto pt = must_unpack<msgpack_test::simple_point>(raw);
  CHECK(pt == msgpack_test::simple_point{123, -55});

  auto strict_err = iguana::from_msgpack<msgpack_test::simple_point>(
      raw, {.allow_unknown_fields = false});
  REQUIRE(!strict_err.has_value());
  CHECK(strict_err.error().code == iguana::errc::unknown_field);
}

TEST_CASE("msgpack struct array compact mode") {
  msgpack_test::nested_config cfg{
      .host = "edge",
      .port = 8443,
      .tls = true,
      .tags = {"a", "b"},
      .note = std::nullopt,
      .access = msgpack_test::role::admin,
      .coords = {3, 4},
  };

  auto compact = must_pack(cfg, {.struct_as_array = true});
  auto named = must_pack(cfg, {.struct_as_array = false});
  CHECK(compact.size() < named.size());
  CHECK(static_cast<uint8_t>(compact[0]) == 0x97);  // fixarray of 7 fields

  auto decoded =
      must_unpack<msgpack_test::nested_config>(compact, {.struct_as_array = true});
  CHECK(decoded == cfg);

  // Mismatched array length fails cleanly
  std::string bad_arr = bytes({0x91, 0x01});  // fixarray(1) for 2-field point
  auto r = iguana::from_msgpack<msgpack_test::simple_point>(
      bad_arr, {.struct_as_array = true});
  REQUIRE(!r.has_value());
  CHECK(r.error().code == iguana::errc::type_mismatch);
}

TEST_CASE("msgpack required fields, custom_codec and unified serialize/deserialize") {
  // Missing required field
  std::map<std::string, int32_t> only_id{{"id", 1}};
  auto r_missing =
      iguana::from_msgpack<msgpack_test::required_record>(must_pack(only_id));
  REQUIRE(!r_missing.has_value());
  CHECK(r_missing.error().code == iguana::errc::missing_required_field);

  // Custom codec roundtrip via generic serialize/deserialize
  msgpack_test::custom_point cp{17, 29};
  auto gen_res =
      iguana::serialize<iguana::msgpack::format>(cp)
          .and_then([](const std::string& buf) {
            return iguana::deserialize<iguana::msgpack::format,
                                       msgpack_test::custom_point>(buf);
          });
  REQUIRE(gen_res.has_value());
  CHECK(*gen_res == cp);
}

TEST_CASE("msgpack error handling") {
  // Unused byte 0xC1
  {
    auto r = iguana::from_msgpack<int32_t>(bytes({0xC1}));
    REQUIRE(!r.has_value());
    CHECK(r.error().code == iguana::errc::invalid_msgpack_type);
  }
  {
    // 0xC1 encountered while skipping an unknown field
    auto r = iguana::from_msgpack<msgpack_test::simple_point>(
        bytes({0x81, 0xA1, 'z', 0xC1}));
    REQUIRE(!r.has_value());
    CHECK(r.error().code == iguana::errc::invalid_msgpack_type);
  }

  // Integer overflow / underflow
  {
    auto r_neg_u = iguana::from_msgpack<uint32_t>(must_pack(-1));
    REQUIRE(!r_neg_u.has_value());
    CHECK(r_neg_u.error().code == iguana::errc::number_out_of_range);

    auto r_big_u8 = iguana::from_msgpack<uint8_t>(must_pack(256));
    REQUIRE(!r_big_u8.has_value());
    CHECK(r_big_u8.error().code == iguana::errc::number_out_of_range);

    auto r_small_i8 = iguana::from_msgpack<int8_t>(must_pack(-129));
    REQUIRE(!r_small_i8.has_value());
    CHECK(r_small_i8.error().code == iguana::errc::number_out_of_range);
  }

  // OOM / truncated length attack (forged array32 of 0xFFFFFFFF elements)
  {
    auto r_oom_arr = iguana::from_msgpack<std::vector<int32_t>>(
        bytes({0xDD, 0xFF, 0xFF, 0xFF, 0xFF}));
    REQUIRE(!r_oom_arr.has_value());
    CHECK(r_oom_arr.error().code == iguana::errc::truncated_data);

    auto r_oom_map = iguana::from_msgpack<std::map<std::string, int>>(
        bytes({0xDF, 0x10, 0x00, 0x00, 0x00}));
    REQUIRE(!r_oom_map.has_value());
    CHECK(r_oom_map.error().code == iguana::errc::truncated_data);

    auto r_trunc_str =
        iguana::from_msgpack<std::string>(bytes({0xA5, 'a', 'b'}));
    REQUIRE(!r_trunc_str.has_value());
    CHECK(r_trunc_str.error().code == iguana::errc::truncated_data);

    auto r_eof_hdr =
        iguana::from_msgpack<std::string>(bytes({0xDA, 0x00}));
    REQUIRE(!r_eof_hdr.has_value());
    CHECK(r_eof_hdr.error().code == iguana::errc::truncated_data);

    auto r_empty = iguana::from_msgpack<std::string>("");
    REQUIRE(!r_empty.has_value());
    CHECK(r_empty.error().code == iguana::errc::truncated_data);
  }

  // max_depth_exceeded
  {
    auto head = std::make_unique<msgpack_test::recursive_node>();
    auto* cur = head.get();
    for (int i = 0; i < 6; ++i) {
      cur->val = i;
      cur->next = std::make_unique<msgpack_test::recursive_node>();
      cur = cur->next.get();
    }
    auto wire = must_pack(head);
    auto r_depth =
        iguana::from_msgpack<std::unique_ptr<msgpack_test::recursive_node>>(
            wire, {.max_depth = 3});
    REQUIRE(!r_depth.has_value());
    CHECK(r_depth.error().code == iguana::errc::max_depth_exceeded);
  }

  // trailing bytes
  {
    auto r_trail = iguana::from_msgpack<int32_t>(bytes({0x01, 0x02}));
    REQUIRE(!r_trail.has_value());
    CHECK(r_trail.error().code == iguana::errc::trailing_characters);
  }
}

TEST_CASE("msgpack vector<bool> roundtrip") {
  const std::vector<bool> src{true, false, true};
  auto wire = iguana::to_msgpack(src);
  REQUIRE(wire.has_value());
  auto back = iguana::from_msgpack<std::vector<bool>>(*wire);
  REQUIRE(back.has_value());
  CHECK(*back == src);
}

TEST_CASE("msgpack variant fatal error preservation and valueless handling") {
  std::variant<int, std::string> v;
  auto res = iguana::from_msgpack(v, bytes({0xC1}));
  REQUIRE(!res.has_value());
  CHECK(res.error().code == iguana::errc::invalid_msgpack_type);

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
  std::variant<int32_t, msgpack_test::valueless_box> valueless(1);
  try {
    valueless.emplace<1>(-1);
  }
  catch (const std::runtime_error&) {
  }
  REQUIRE(valueless.valueless_by_exception());
  auto wres = iguana::to_msgpack(valueless);
  REQUIRE(!wres.has_value());
  CHECK(wres.error().code == iguana::errc::invalid_argument);
#endif
}

TEST_CASE("msgpack nullptr_t, fixed span, ext32 skip, and capped reserve") {
  // nullptr_t roundtrip & invalid inputs
  auto nil_wire = iguana::to_msgpack(nullptr);
  REQUIRE(nil_wire.has_value());
  CHECK(*nil_wire == bytes({0xC0}));
  auto nil_back = iguana::from_msgpack<std::nullptr_t>(*nil_wire);
  REQUIRE(nil_back.has_value());
  CHECK(*nil_back == nullptr);

  auto nil_c1 = iguana::from_msgpack<std::nullptr_t>(bytes({0xC1}));
  REQUIRE(!nil_c1.has_value());
  CHECK(nil_c1.error().code == iguana::errc::invalid_msgpack_type);

  auto nil_bad = iguana::from_msgpack<std::nullptr_t>(bytes({0x01}));
  REQUIRE(!nil_bad.has_value());
  CHECK(nil_bad.error().code == iguana::errc::type_mismatch);

  // Top-level fixed-extent std::span<const std::byte, 4>
  const std::array<std::byte, 4> raw4{std::byte{0x12}, std::byte{0x34},
                                      std::byte{0x56}, std::byte{0x78}};
  std::span<const std::byte, 4> sp4(raw4);
  auto sp_wire = iguana::to_msgpack(sp4);
  REQUIRE(sp_wire.has_value());
  std::array<std::byte, 4> dummy{};
  std::span<const std::byte, 4> sp_dst(dummy);
  REQUIRE(iguana::from_msgpack(sp_dst, *sp_wire).has_value());
  CHECK(sp_dst[0] == std::byte{0x12});
  CHECK(sp_dst[3] == std::byte{0x78});

  auto sp_bad = iguana::from_msgpack(sp_dst, bytes({0xC4, 0x02, 0x01, 0x02}));
  REQUIRE(!sp_bad.has_value());
  CHECK(sp_bad.error().code == iguana::errc::type_mismatch);

  // ext32 with 0xFFFFFFFF length must fail with truncated_data without wrapping
  auto ext_err = iguana::from_msgpack<msgpack_test::simple_point>(bytes(
      {0x83, 0xA1, 'x', 0x01, 0xA3, 'e', 'x', 't', 0xC9, 0xFF, 0xFF, 0xFF, 0xFF,
       0xA1, 'y', 0x02}));
  REQUIRE(!ext_err.has_value());
  CHECK(ext_err.error().code == iguana::errc::truncated_data);

  // Capped initial reserve prevents OOM on large value_type forged counts
  struct BigStruct {
    std::array<uint8_t, 4096> pad{};
  };
  std::string forged_big = bytes({0xDD, 0x00, 0x0F, 0x42, 0x40});
  forged_big.append(1000000u, '\0');
  std::vector<BigStruct> big_vec;
  auto oom_guard = iguana::from_msgpack(big_vec, forged_big);
  REQUIRE(!oom_guard.has_value());
  CHECK(oom_guard.error().code == iguana::errc::type_mismatch);
}
