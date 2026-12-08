#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
#include <stdexcept>
#endif

#include "iguana/pb.hpp"

namespace pb_test {

enum class status : int32_t { unknown = 0, ok = 1, err = 2 };
enum class alias_code : int32_t {
  none = 0,
  started = 1,
  running = 1,
  done = 2
};

struct simple_int {
  int32_t a;
};

struct simple_str {
  std::string b;
};

struct sub_msg {
  int32_t x;
  std::string y;
  bool operator==(const sub_msg&) const = default;
};

struct proto_parent {
  status st{};
  alias_code code{};
  sub_msg primary{};
  std::vector<sub_msg> extras{};
  std::map<std::string, sub_msg> lookup{};
  std::set<int32_t> tags{};
  std::array<int32_t, 2> bounds{};
  std::variant<std::monostate, int32_t, sub_msg> payload{};
};

struct uuid16 {
  std::array<uint8_t, 16> bytes{};
  bool operator==(const uuid16&) const = default;
};

struct millis_ts {
  int64_t ms{};
  bool operator==(const millis_ts&) const = default;
};

struct fixed_tag32 {
  uint32_t raw{};
  bool operator==(const fixed_tag32&) const = default;
};

struct all_types {
  int32_t i32{};
  int64_t i64{};
  uint32_t u32{};
  uint64_t u64{};
  iguana::pb::sint32 s32{};
  iguana::pb::sint64 s64{};
  iguana::pb::fixed32 f32{};
  iguana::pb::fixed64 f64{};
  iguana::pb::sfixed32 sf32{};
  iguana::pb::sfixed64 sf64{};
  float flt{};
  double dbl{};
  bool flag{};
  status st{};
  std::string str{};
  std::optional<int32_t> opt_i32{};
  std::optional<sub_msg> opt_sub{};
  std::vector<int32_t> rep_i32{};
  std::vector<std::string> rep_str{};
  std::vector<sub_msg> rep_sub{};
  std::map<std::string, int32_t> mp{};
  std::variant<std::monostate, int32_t, std::string, sub_msg> oneof_val{};
  sub_msg nested{};
};

struct node {
  int32_t val{};
  std::unique_ptr<node> next{};
};

class schema_configured {
 public:
  schema_configured() = default;
  schema_configured(int32_t id, int64_t ts, std::string payload,
                    std::variant<int32_t, std::string> choice,
                    std::string unknown = {})
      : id_(id),
        ts_(ts),
        payload_(std::move(payload)),
        choice_(std::move(choice)),
        unknown_(std::move(unknown)) {}

  int32_t id_{};
  int64_t ts_{};
  std::string payload_{};
  std::variant<int32_t, std::string> choice_{};
  std::string unknown_{};
  int skipped_local_{777};
};

struct sparse_tags {
  int32_t a{};
  std::string b{};
  int32_t c{};
  bool operator==(const sparse_tags&) const = default;
};

struct sv_msg {
  std::string_view text;
};

struct fixed_span_msg {
  std::span<const std::byte, 4> fixed_sp;
};

struct utf8_and_binary {
  std::string text;
  std::string bin_pb;
  std::string bin_attr;
  bool operator==(const utf8_and_binary&) const = default;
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

}  // namespace pb_test

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
template <>
struct refl::meta_config<pb_test::valueless_box> {
  static constexpr auto fields =
      std::make_tuple(refl::field<&pb_test::valueless_box::x>());
};
#endif

template <>
struct refl::meta_config<pb_test::schema_configured> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&pb_test::schema_configured::id_>(
          refl::alias<"id">, iguana::pb::tag<1>, iguana::pb::zigzag),
      refl::field<&pb_test::schema_configured::ts_>(
          refl::alias<"ts">, iguana::pb::tag<5>, iguana::pb::fixed),
      refl::field<&pb_test::schema_configured::payload_>(
          refl::alias<"payload">, iguana::pb::tag<10>, iguana::pb::bytes),
      refl::field<&pb_test::schema_configured::choice_>(
          refl::alias<"choice">, iguana::pb::oneof<20, 21>),
      refl::field<&pb_test::schema_configured::unknown_>(
          iguana::pb::unknown_fields),
      refl::field<&pb_test::schema_configured::skipped_local_>(refl::skip));
};

template <>
struct refl::meta_config<pb_test::sparse_tags> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&pb_test::sparse_tags::a>(iguana::pb::tag<1>),
      refl::field<&pb_test::sparse_tags::b>(iguana::pb::tag<500>),
      refl::field<&pb_test::sparse_tags::c>(iguana::pb::tag<100000>));
};

template <>
struct refl::meta_config<pb_test::fixed_span_msg> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&pb_test::fixed_span_msg::fixed_sp>(iguana::pb::tag<1>));
};

template <>
struct refl::meta_config<pb_test::utf8_and_binary> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&pb_test::utf8_and_binary::text>(iguana::pb::tag<1>),
      refl::field<&pb_test::utf8_and_binary::bin_pb>(iguana::pb::tag<2>,
                                                     iguana::pb::bytes),
      refl::field<&pb_test::utf8_and_binary::bin_attr>(iguana::pb::tag<3>,
                                                       iguana::binary));
};

template <>
struct refl::enum_config<pb_test::alias_code> {
  static constexpr std::array entries = {
      refl::enum_entry<pb_test::alias_code>{pb_test::alias_code::none, "none"},
      refl::enum_entry<pb_test::alias_code>{pb_test::alias_code::started,
                                            "started"},
      refl::enum_entry<pb_test::alias_code>{pb_test::alias_code::running,
                                            "running"},
      refl::enum_entry<pb_test::alias_code>{pb_test::alias_code::done, "done"},
  };
};

template <>
struct iguana::custom_codec<pb_test::uuid16, iguana::pb::format> {
  static constexpr iguana::pb::wire_type wire =
      iguana::pb::wire_type::length_delimited;
  static constexpr std::string_view proto_type_name = "bytes";

  static bool is_default(const pb_test::uuid16& v) noexcept {
    for (uint8_t b : v.bytes) {
      if (b != 0) return false;
    }
    return true;
  }

  static iguana::expected<void, iguana::error> write(
      const pb_test::uuid16& v, iguana::codec::byte_sink<std::string>& sink,
      const iguana::pb::write_options&) {
    if (v.bytes[0] == 0xFFu && v.bytes[15] == 0xFFu) {
      return iguana::make_error(iguana::errc::invalid_argument, 0,
                                "sentinel uuid rejected");
    }
    sink.append_bytes(v.bytes.data(), v.bytes.size());
    return {};
  }

  static iguana::expected<void, iguana::error> read(
      pb_test::uuid16& v, iguana::codec::binary_cursor& cur,
      const iguana::pb::read_options&) {
    if (cur.remaining() != 16u) {
      return cur.make_err(iguana::errc::type_mismatch,
                          "uuid16 requires exactly 16 bytes");
    }
    auto sp = cur.read_span(16u);
    if (!sp) return iguana::unexpected<iguana::error>(sp.error());
    std::memcpy(v.bytes.data(), sp->data(), 16u);
    return {};
  }
};

template <>
struct iguana::custom_codec<pb_test::millis_ts, iguana::pb::format> {
  static constexpr iguana::pb::wire_type wire = iguana::pb::wire_type::varint;
  static constexpr std::string_view proto_type_name = "int64";

  static bool is_default(const pb_test::millis_ts& v) noexcept {
    return v.ms == 0;
  }

  static iguana::expected<void, iguana::error> write(
      const pb_test::millis_ts& v, iguana::codec::byte_sink<std::string>& sink,
      const iguana::pb::write_options&) {
    iguana::pb::detail::encode_varint(
        iguana::pb::detail::to_varint_u64(v.ms), sink);
    return {};
  }

  static iguana::expected<void, iguana::error> read(
      pb_test::millis_ts& v, iguana::codec::binary_cursor& cur,
      const iguana::pb::read_options&) {
    auto r = iguana::pb::detail::decode_varint(cur);
    if (!r) return iguana::unexpected<iguana::error>(r.error());
    v.ms = static_cast<int64_t>(*r);
    return {};
  }
};

template <>
struct iguana::custom_codec<pb_test::fixed_tag32, iguana::pb::format> {
  static constexpr iguana::pb::wire_type wire = iguana::pb::wire_type::fixed32;
  static constexpr std::string_view proto_type_name = "fixed32";

  static iguana::expected<void, iguana::error> write(
      const pb_test::fixed_tag32& v,
      iguana::codec::byte_sink<std::string>& sink,
      const iguana::pb::write_options&) {
    sink.write_le(v.raw);
    return {};
  }

  static iguana::expected<void, iguana::error> read(
      pb_test::fixed_tag32& v, iguana::codec::binary_cursor& cur,
      const iguana::pb::read_options&) {
    auto r = cur.read_le<uint32_t>();
    if (!r) return iguana::unexpected<iguana::error>(r.error());
    v.raw = *r;
    return {};
  }
};

namespace {
std::string bytes_of(std::initializer_list<uint8_t> list) {
  std::string s;
  s.reserve(list.size());
  for (uint8_t b : list) {
    s.push_back(static_cast<char>(b));
  }
  return s;
}
}  // namespace

using namespace iguana;

TEST_CASE("pb canonical wire vectors") {
  // int32 a = 150 -> 08 96 01
  {
    pb_test::simple_int m{150};
    auto bin = to_pb(m);
    REQUIRE(bin.has_value());
    CHECK(*bin == bytes_of({0x08, 0x96, 0x01}));
    auto back = from_pb<pb_test::simple_int>(*bin);
    REQUIRE(back.has_value());
    CHECK(back->a == 150);
  }
  // Negative int32 = -1 -> 10-byte sign-extended varint
  {
    pb_test::simple_int m{-1};
    auto bin = to_pb(m);
    REQUIRE(bin.has_value());
    CHECK(*bin == bytes_of({0x08, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                            0xFF, 0xFF, 0x01}));
    auto back = from_pb<pb_test::simple_int>(*bin);
    REQUIRE(back.has_value());
    CHECK(back->a == -1);
  }
  // string b = "testing" (tag 1) -> 0a 07 "testing"
  {
    pb_test::simple_str m{"testing"};
    auto bin = to_pb(m);
    REQUIRE(bin.has_value());
    CHECK(*bin == bytes_of({0x0A, 0x07, 't', 'e', 's', 't', 'i', 'n', 'g'}));
    auto back = from_pb<pb_test::simple_str>(*bin);
    REQUIRE(back.has_value());
    CHECK(back->b == "testing");
  }
  // Default values omitted in proto3
  {
    pb_test::simple_int m{0};
    auto bin = to_pb(m);
    REQUIRE(bin.has_value());
    CHECK(bin->empty());
  }
}

TEST_CASE("pb all types roundtrip and optional/oneof presence") {
  pb_test::all_types src{};
  src.i32 = -42;
  src.i64 = -1234567890123LL;
  src.u32 = 42u;
  src.u64 = 9876543210ULL;
  src.s32 = {-77};
  src.s64 = {-8888888888LL};
  src.f32 = {0x12345678u};
  src.f64 = {0x0102030405060708ULL};
  src.sf32 = {-999};
  src.sf64 = {-123456};
  src.flt = 1.5f;
  src.dbl = -2.25;
  src.flag = true;
  src.st = pb_test::status::err;
  src.str = "hello protobuf";
  src.opt_i32 = 0;  // explicit presence of 0 MUST survive roundtrip!
  src.opt_sub = pb_test::sub_msg{0, ""};  // explicit empty submessage!
  src.rep_i32 = {1, -2, 300};
  src.rep_str = {"alpha", "", "beta"};
  src.rep_sub = {{1, "a"}, {0, ""}, {2, "b"}};
  src.mp = {{"k1", 10}, {"k2", 0}, {"", 99}};
  src.oneof_val = pb_test::sub_msg{55, "one"};
  src.nested = {7, "nest"};

  auto bin = serialize<pb::format>(src);
  REQUIRE(bin.has_value());

  auto dst = deserialize<pb::format, pb_test::all_types>(*bin);
  REQUIRE(dst.has_value());
  CHECK(dst->i32 == src.i32);
  CHECK(dst->i64 == src.i64);
  CHECK(dst->u32 == src.u32);
  CHECK(dst->u64 == src.u64);
  CHECK(dst->s32 == src.s32);
  CHECK(dst->s64 == src.s64);
  CHECK(dst->f32 == src.f32);
  CHECK(dst->f64 == src.f64);
  CHECK(dst->sf32 == src.sf32);
  CHECK(dst->sf64 == src.sf64);
  CHECK(dst->flt == src.flt);
  CHECK(dst->dbl == src.dbl);
  CHECK(dst->flag == src.flag);
  CHECK(dst->st == src.st);
  CHECK(dst->str == src.str);
  REQUIRE(dst->opt_i32.has_value());
  CHECK(*dst->opt_i32 == 0);
  REQUIRE(dst->opt_sub.has_value());
  CHECK(*dst->opt_sub == *src.opt_sub);
  CHECK(dst->rep_i32 == src.rep_i32);
  CHECK(dst->rep_str == src.rep_str);
  CHECK(dst->rep_sub == src.rep_sub);
  CHECK(dst->mp == src.mp);
  REQUIRE(std::holds_alternative<pb_test::sub_msg>(dst->oneof_val));
  CHECK(std::get<pb_test::sub_msg>(dst->oneof_val) ==
        std::get<pb_test::sub_msg>(src.oneof_val));
  CHECK(dst->nested == src.nested);
}

TEST_CASE("pb recursive unique_ptr and zero-copy string_view") {
  pb_test::node n;
  n.val = 1;
  n.next = std::make_unique<pb_test::node>();
  n.next->val = 2;
  n.next->next = std::make_unique<pb_test::node>();
  n.next->next->val = 3;

  auto bin = to_pb(n);
  REQUIRE(bin.has_value());
  auto back = from_pb<pb_test::node>(*bin);
  REQUIRE(back.has_value());
  CHECK(back->val == 1);
  REQUIRE(back->next != nullptr);
  CHECK(back->next->val == 2);
  REQUIRE(back->next->next != nullptr);
  CHECK(back->next->next->val == 3);
  CHECK(back->next->next->next == nullptr);

  auto str_bin = to_pb(pb_test::simple_str{"zero-copy-view"});
  REQUIRE(str_bin.has_value());
  auto sv_res = from_pb<pb_test::sv_msg>(*str_bin);
  REQUIRE(sv_res.has_value());
  CHECK(sv_res->text == "zero-copy-view");
  CHECK(sv_res->text.data() >= str_bin->data());
  CHECK(sv_res->text.data() < str_bin->data() + str_bin->size());
}

TEST_CASE("pb wire interoperability: unpacked repeated, reversed map, merge, oneof") {
  // Unpacked repeated int32 for field 18 in all_types (tag 18 -> 18<<3 = 0x90 0x01)
  // Plus packed repeated in same stream -> both appended in order
  struct rep_holder {
    std::vector<int32_t> nums;
  };
  // field 1 varint (0x08): two unpacked entries [10, 20], then packed [30, 40]
  std::string wire = bytes_of({
      0x08, 10,              // unpacked 10
      0x08, 20,              // unpacked 20
      0x0A, 0x02, 30, 40     // packed [30, 40]
  });
  auto rep_out = from_pb<rep_holder>(wire);
  REQUIRE(rep_out.has_value());
  CHECK(rep_out->nums == std::vector<int32_t>{10, 20, 30, 40});

  // Map with reversed field order inside entry (field 2 before field 1) and duplicate key
  struct map_holder {
    std::map<std::string, int32_t> m;
  };
  // Entry 1: field 2 (0x10) = 100, field 1 (0x0A) = 1 "a" -> len 5
  // Entry 2: field 1 (0x0A) = 1 "a", field 2 (0x10) = 200 -> duplicate last-wins!
  std::string map_wire = bytes_of({
      0x0A, 0x05, 0x10, 100, 0x0A, 0x01, 'a',
      0x0A, 0x05, 0x0A, 0x01, 'a', 0x10, 200 & 0x7F
  });
  // 200 varint is c8 01 -> fix entry 2 length to 6
  map_wire = bytes_of({
      0x0A, 0x05, 0x10, 100, 0x0A, 0x01, 'a',
      0x0A, 0x06, 0x0A, 0x01, 'a', 0x10, 0xC8, 0x01
  });
  auto m_out = from_pb<map_holder>(map_wire);
  REQUIRE(m_out.has_value());
  REQUIRE(m_out->m.size() == 1);
  CHECK(m_out->m["a"] == 200);

  // Nested message merge across duplicate occurrences of same field
  struct outer_merge {
    pb_test::sub_msg sub;
  };
  std::string merge_wire = bytes_of({
      0x0A, 0x02, 0x08, 42,                  // sub.x = 42
      0x0A, 0x04, 0x12, 0x02, 'o', 'k'       // sub.y = "ok"
  });
  auto merged = from_pb<outer_merge>(merge_wire);
  REQUIRE(merged.has_value());
  CHECK(merged->sub.x == 42);
  CHECK(merged->sub.y == "ok");

  // Oneof message merge when same alt repeats, and switch when alt changes
  struct oneof_holder {
    std::variant<std::monostate, int32_t, pb_test::sub_msg> u;
  };
  // field 2 (sub_msg): x=9; then field 2 (sub_msg): y="z" -> merges!
  std::string oo_merge = bytes_of({
      0x12, 0x02, 0x08, 9,
      0x12, 0x03, 0x12, 0x01, 'z'
  });
  auto oo_res = from_pb<oneof_holder>(oo_merge);
  REQUIRE(oo_res.has_value());
  REQUIRE(std::holds_alternative<pb_test::sub_msg>(oo_res->u));
  CHECK(std::get<pb_test::sub_msg>(oo_res->u) == pb_test::sub_msg{9, "z"});
}

TEST_CASE("pb meta_config tags, zigzag/fixed, unknown_fields, sparse tags, to_proto") {
  pb_test::schema_configured sc{-15, 0x1122334455667788LL,
                                std::string("\x00\x01\x02", 3),
                                std::string("hi")};
  auto bin = to_pb(sc);
  REQUIRE(bin.has_value());

  // Append unknown field #999 (varint 42) + unknown start_group/end_group #998
  std::string unknown_bytes = bytes_of({
      0xB8, 0x3E, 42,              // field 999 (999<<3|0 = 7992 -> b8 3e), val=42
      0xB3, 0x3E, 0x08, 0x01,      // field 998 start_group + inner field 1=1
      0xB4, 0x3E                   // field 998 end_group
  });
  std::string with_unknown = *bin + unknown_bytes;

  auto back = from_pb<pb_test::schema_configured>(with_unknown);
  REQUIRE(back.has_value());
  CHECK(back->id_ == -15);
  CHECK(back->ts_ == 0x1122334455667788LL);
  CHECK(back->payload_ == std::string("\x00\x01\x02", 3));
  CHECK(std::get<std::string>(back->choice_) == "hi");
  CHECK(back->skipped_local_ == 777);
  CHECK(back->unknown_ == unknown_bytes);

  // Re-serializing preserves unknown_fields verbatim!
  auto re_ser = to_pb(*back);
  REQUIRE(re_ser.has_value());
  CHECK(*re_ser == with_unknown);

  // Sparse tags > 256 (sorted binary search lookup in static_int_map)
  static_assert(!decltype(pb::detail::pb_meta<pb_test::sparse_tags>::tag_map)::is_dense);
  pb_test::sparse_tags sp{11, "bigtag", 22};
  auto sp_bin = to_pb(sp);
  REQUIRE(sp_bin.has_value());
  auto sp_back = from_pb<pb_test::sparse_tags>(*sp_bin);
  REQUIRE(sp_back.has_value());
  CHECK(*sp_back == sp);

  // to_proto schema generation
  auto proto = pb::to_proto<pb_test::schema_configured>("MyMsg");
  CHECK(proto.find("syntax = \"proto3\";") != std::string::npos);
  CHECK(proto.find("message MyMsg") != std::string::npos);
  CHECK(proto.find("sint32 id = 1;") != std::string::npos);
  CHECK(proto.find("sfixed64 ts = 5;") != std::string::npos);
  CHECK(proto.find("bytes payload = 10;") != std::string::npos);
  CHECK(proto.find("oneof choice") != std::string::npos);
  CHECK(proto.find("skipped_local") == std::string::npos);
}

TEST_CASE("pb malformed wire error handling") {
  pb_test::simple_int m{};

  // Truncated varint
  auto e1 = from_pb(m, bytes_of({0x08, 0x80}));
  CHECK(!e1.has_value());
  CHECK(e1.error().code == errc::truncated_data);

  // Varint overflow (> 10 bytes / > 64 bits)
  auto e2 = from_pb(m, bytes_of({0x08, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                 0xFF, 0xFF, 0xFF, 0xFF, 0x02}));
  CHECK(!e2.has_value());
  CHECK(e2.error().code == errc::varint_overflow);

  // Wire type mismatch (field 1 expects varint, given length_delimited)
  auto e3 = from_pb(m, bytes_of({0x0A, 0x01, 0x00}));
  CHECK(!e3.has_value());
  CHECK(e3.error().code == errc::wire_type_mismatch);

  // Invalid wire type 6
  auto e4 = from_pb(m, bytes_of({0x0E}));
  CHECK(!e4.has_value());
  CHECK(e4.error().code == errc::invalid_wire_type);

  // Field number 0 invalid
  auto e5 = from_pb(m, bytes_of({0x00}));
  CHECK(!e5.has_value());
  CHECK(e5.error().code == errc::invalid_field_number);

  // Truncated length-delimited string
  pb_test::simple_str ms{};
  auto e6 = from_pb(ms, bytes_of({0x0A, 0x05, 'a', 'b'}));
  CHECK(!e6.has_value());
  CHECK(e6.error().code == errc::truncated_data);

  // Invalid packed fixed length
  struct f32_rep {
    std::vector<pb::fixed32> vals;
  };
  auto e7 = from_pb<f32_rep>(bytes_of({0x0A, 0x03, 1, 2, 3}));
  CHECK(!e7.has_value());
  CHECK(e7.error().code == errc::invalid_packed_length);

  // Max depth exceeded
  std::string deep_wire = bytes_of({0x12, 0x04, 0x12, 0x02, 0x08, 0x01});
  pb_test::node rn{};
  auto e8 = from_pb(rn, deep_wire, {.max_depth = 1});
  CHECK(!e8.has_value());
  CHECK(e8.error().code == errc::max_depth_exceeded);
}

TEST_CASE("pb_size, to_pb span overload, small_size_vec overflow, and packed bulk fixed") {
  struct packed_fixed_bundle {
    std::vector<double> dbls;
    std::vector<float> flts;
    std::vector<pb::fixed32> f32s;
    std::vector<pb::fixed64> f64s;
    std::vector<pb::sfixed32> sf32s;
    std::vector<pb::sfixed64> sf64s;
    bool operator==(const packed_fixed_bundle&) const = default;
  };

  packed_fixed_bundle pfb{
      {1.5, -2.25, 3.125, 0.0, 100.5},
      {0.5f, -1.5f, 42.25f},
      {{1u}, {0x12345678u}, {0xFFFFFFFFu}},
      {{10ull}, {0x0102030405060708ull}},
      {{-1}, {123456}},
      {{-9876543210ll}, {42ll}},
  };

  const size_t expected_sz = pb_size(pfb);
  std::string str_out;
  REQUIRE(to_pb(pfb, str_out).has_value());
  CHECK(str_out.size() == expected_sz);

  // pb::write_options overload check alongside string& and span overloads
  auto str_with_opts = to_pb(pfb, pb::write_options{});
  REQUIRE(str_with_opts.has_value());
  CHECK(*str_with_opts == str_out);

  // Exact fit span
  std::vector<std::byte> exact_buf(expected_sz);
  auto wr_exact = to_pb(pfb, std::span<std::byte>(exact_buf));
  REQUIRE(wr_exact.has_value());
  CHECK(*wr_exact == expected_sz);
  CHECK(std::string_view(reinterpret_cast<const char*>(exact_buf.data()),
                         exact_buf.size()) == str_out);

  // Larger span (direct container -> std::span<std::byte> conversion)
  std::vector<std::byte> large_buf(expected_sz + 32);
  auto wr_large = to_pb(pfb, large_buf);
  REQUIRE(wr_large.has_value());
  CHECK(*wr_large == expected_sz);
  auto pfb_back = from_pb<packed_fixed_bundle>(
      std::string_view(reinterpret_cast<const char*>(large_buf.data()),
                       *wr_large));
  REQUIRE(pfb_back.has_value());
  CHECK(*pfb_back == pfb);

  // Too-small span returns buffer_overflow
  if (expected_sz > 0) {
    std::vector<std::byte> small_buf(expected_sz - 1);
    auto wr_small = to_pb(pfb, small_buf);
    REQUIRE(!wr_small.has_value());
    CHECK(wr_small.error().code == errc::buffer_overflow);
  }

  // Flat message append + span write (covers C++23 resize_and_overwrite flat path)
  struct flat_order_like {
    int32_t id;
    double price;
    int64_t volume;
    bool operator==(const flat_order_like&) const = default;
  };
  flat_order_like flat_val{123456, 99.95, 100000};
  std::string flat_prefixed = "HDR:";
  flat_prefixed.reserve(64);
  REQUIRE(to_pb(flat_val, flat_prefixed).has_value());
  CHECK(flat_prefixed.substr(0, 4) == "HDR:");
  std::array<std::byte, 64> flat_span_buf{};
  auto flat_span_n = to_pb(flat_val, std::span<std::byte>(flat_span_buf));
  REQUIRE(flat_span_n.has_value());
  CHECK(flat_prefixed.size() == 4 + *flat_span_n);
  CHECK(std::string_view(flat_prefixed).substr(4) ==
        std::string_view(reinterpret_cast<const char*>(flat_span_buf.data()),
                         *flat_span_n));
  auto flat_back = from_pb<flat_order_like>(
      std::string_view(flat_prefixed).substr(4));
  REQUIRE(flat_back.has_value());
  CHECK(*flat_back == flat_val);

  // small_size_vec overflow (> 32 nested sub-messages) + append semantics
  struct many_nested {
    std::vector<pb_test::sub_msg> items;
    bool operator==(const many_nested&) const = default;
  };
  many_nested mn{};
  for (int32_t i = 0; i < 45; ++i) {
    mn.items.push_back(pb_test::sub_msg{i, (i % 5 == 0) ? "" : "item_" + std::to_string(i)});
  }
  std::string prefixed = "HDR:";
  REQUIRE(to_pb(mn, prefixed).has_value());
  CHECK(prefixed.substr(0, 4) == "HDR:");
  CHECK(prefixed.size() == 4 + pb_size(mn));
  auto mn_back = from_pb<many_nested>(std::string_view(prefixed).substr(4));
  REQUIRE(mn_back.has_value());
  CHECK(*mn_back == mn);
}

TEST_CASE("pb vector<bool> roundtrip preserves packed bits") {
  struct bool_bundle {
    std::vector<bool> flags;
    bool operator==(const bool_bundle&) const = default;
  };
  bool_bundle src{{true, false, true, true, false}};
  CHECK(pb_size(src) > 0);
  auto wire = to_pb(src);
  REQUIRE(wire.has_value());
  CHECK(wire->size() == pb_size(src));
  auto back = from_pb<bool_bundle>(*wire);
  REQUIRE(back.has_value());
  CHECK(*back == src);
}

TEST_CASE("pb std::byte containers encode as raw proto bytes") {
  struct raw_bytes_msg {
    std::vector<std::byte> payload;
    bool operator==(const raw_bytes_msg&) const = default;
  };
  raw_bytes_msg src{{std::byte{0x00}, std::byte{0x7F}, std::byte{0x80},
                     std::byte{0xFF}}};
  auto wire = to_pb(src);
  REQUIRE(wire.has_value());
  // Tag 1 (0x0A), length 4 (0x04), followed by 4 raw bytes (no varint expansion)
  REQUIRE(wire->size() == 6u);
  CHECK(static_cast<uint8_t>((*wire)[0]) == 0x0Au);
  CHECK(static_cast<uint8_t>((*wire)[1]) == 0x04u);
  CHECK(static_cast<uint8_t>((*wire)[4]) == 0x80u);
  CHECK(static_cast<uint8_t>((*wire)[5]) == 0xFFu);

  auto back = from_pb<raw_bytes_msg>(*wire);
  REQUIRE(back.has_value());
  CHECK(*back == src);

  // to_proto emits "bytes", not "repeated byte"
  const std::string schema = iguana::pb::to_proto<raw_bytes_msg>("RawBytesMsg");
  CHECK(schema.find("  bytes payload = 1;") != std::string::npos);

  // std::array<std::byte, 4>, dynamic span, and fixed-extent span
  struct multi_bytes_msg {
    std::array<std::byte, 4> arr;
    std::span<const std::byte> dyn_sp;
  };
  std::array<std::byte, 3> sp_src{std::byte{0x11}, std::byte{0x22},
                                  std::byte{0x33}};
  multi_bytes_msg mb{
      {std::byte{0x01}, std::byte{0x02}, std::byte{0x83}, std::byte{0xFE}},
      sp_src};
  auto mb_wire = to_pb(mb);
  REQUIRE(mb_wire.has_value());
  auto mb_back = from_pb<multi_bytes_msg>(*mb_wire);
  REQUIRE(mb_back.has_value());
  CHECK(mb_back->arr == mb.arr);
  REQUIRE(mb_back->dyn_sp.size() == 3u);
  CHECK(mb_back->dyn_sp[0] == std::byte{0x11});
  CHECK(mb_back->dyn_sp[2] == std::byte{0x33});

  std::array<std::byte, 4> init_buf{};
  pb_test::fixed_span_msg fs_src{std::span<const std::byte, 4>(mb.arr)};
  auto fs_wire = to_pb(fs_src);
  REQUIRE(fs_wire.has_value());
  pb_test::fixed_span_msg fs_dst{std::span<const std::byte, 4>(init_buf)};
  REQUIRE(from_pb(fs_dst, *fs_wire).has_value());
  CHECK(fs_dst.fixed_sp[0] == std::byte{0x01});
  CHECK(fs_dst.fixed_sp[3] == std::byte{0xFE});

  // Length mismatch for fixed-extent span returns type_mismatch
  struct dyn_span_msg {
    std::span<const std::byte> sp;
  };
  auto short_wire = to_pb(dyn_span_msg{sp_src});
  REQUIRE(short_wire.has_value());
  pb_test::fixed_span_msg fs_bad{std::span<const std::byte, 4>(init_buf)};
  auto bad_res = from_pb(fs_bad, *short_wire);
  REQUIRE(!bad_res.has_value());
  CHECK(bad_res.error().code == errc::type_mismatch);
}

TEST_CASE("pb repeated many small packed chunks decode cleanly") {
  struct multi_packed {
    std::vector<int32_t> vars;
    std::vector<iguana::pb::fixed32> f32s;
  };
  std::string wire;
  wire.reserve(2000 * 9);
  for (uint32_t i = 0; i < 2000; ++i) {
    // Field 1 (varint packed): tag 0x0A, len=1, val=(i % 100)
    wire.push_back(static_cast<char>(0x0A));
    wire.push_back(static_cast<char>(0x01));
    wire.push_back(static_cast<char>(i % 100u));
    // Field 2 (fixed32 packed): tag 0x12, len=4, little-endian i
    wire.push_back(static_cast<char>(0x12));
    wire.push_back(static_cast<char>(0x04));
    wire.push_back(static_cast<char>(i & 0xFFu));
    wire.push_back(static_cast<char>((i >> 8) & 0xFFu));
    wire.push_back(static_cast<char>((i >> 16) & 0xFFu));
    wire.push_back(static_cast<char>((i >> 24) & 0xFFu));
  }
  auto res = from_pb<multi_packed>(wire);
  REQUIRE(res.has_value());
  REQUIRE(res->vars.size() == 2000u);
  REQUIRE(res->f32s.size() == 2000u);
  for (uint32_t i = 0; i < 2000; ++i) {
    CHECK(res->vars[i] == static_cast<int32_t>(i % 100u));
    CHECK(res->f32s[i].value == i);
  }
}

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
TEST_CASE("pb valueless variant returns invalid_argument without abort") {
  struct inner_oneof {
    std::variant<int32_t, pb_test::valueless_box> choice;
  };
  struct outer_oneof {
    inner_oneof inner;
  };

  std::variant<int32_t, pb_test::valueless_box> valueless(1);
  try {
    valueless.emplace<1>(-1);
  }
  catch (const std::runtime_error&) {
  }
  REQUIRE(valueless.valueless_by_exception());

  outer_oneof msg{{valueless}};
  auto r_str = to_pb(msg);
  REQUIRE(!r_str.has_value());
  CHECK(r_str.error().code == errc::invalid_argument);

  std::array<std::byte, 32> buf{};
  auto r_span = to_pb(msg, std::span<std::byte>(buf));
  REQUIRE(!r_span.has_value());
  CHECK(r_span.error().code == errc::invalid_argument);
}
#endif

TEST_CASE("pb configurable UTF-8 validation, iguana::binary, and max_message_size") {
  const std::string raw_non_utf8("\xFF\xFE\x00\x80", 4);
  pb_test::utf8_and_binary bad_text{raw_non_utf8, raw_non_utf8, raw_non_utf8};

  // Default options preserve backwards compatibility.
  auto wire_compat = to_pb(bad_text);
  REQUIRE(wire_compat.has_value());
  auto back_compat = from_pb<pb_test::utf8_and_binary>(*wire_compat);
  REQUIRE(back_compat.has_value());
  CHECK(*back_compat == bad_text);

  // Strict UTF-8 mode rejects invalid UTF-8 in string fields on write & read.
  auto w_bad = to_pb(bad_text, pb::write_options{.validate_utf8 = true});
  REQUIRE(!w_bad.has_value());
  CHECK(w_bad.error().code == errc::invalid_utf8);

  auto r_bad =
      from_pb<pb_test::utf8_and_binary>(*wire_compat, {.validate_utf8 = true});
  REQUIRE(!r_bad.has_value());
  CHECK(r_bad.error().code == errc::invalid_utf8);

  // Valid UTF-8 in string + arbitrary non-UTF-8 in pb::bytes and iguana::binary succeed.
  pb_test::utf8_and_binary valid_msg{"hello 世界 😀", raw_non_utf8, raw_non_utf8};
  auto w_ok = to_pb(valid_msg, pb::write_options{.validate_utf8 = true});
  REQUIRE(w_ok.has_value());
  auto r_ok = from_pb<pb_test::utf8_and_binary>(*w_ok, {.validate_utf8 = true});
  REQUIRE(r_ok.has_value());
  CHECK(*r_ok == valid_msg);

  // Both pb::bytes and iguana::binary export as `bytes` in to_proto.
  const std::string schema =
      pb::to_proto<pb_test::utf8_and_binary>("Utf8AndBinary");
  CHECK(schema.find("  string text = 1;") != std::string::npos);
  CHECK(schema.find("  bytes bin_pb = 2;") != std::string::npos);
  CHECK(schema.find("  bytes bin_attr = 3;") != std::string::npos);

  // max_message_size limit blocks oversized wire inputs.
  auto r_too_big = from_pb<pb_test::utf8_and_binary>(
      *w_ok, {.max_message_size = w_ok->size() - 1});
  REQUIRE(!r_too_big.has_value());
  CHECK(r_too_big.error().code == errc::buffer_overflow);
}

TEST_CASE("pb std::set, std::array<T, N>, and map key constraints") {
  static_assert(pb::detail::pb_valid_map_key<int32_t>);
  static_assert(pb::detail::pb_valid_map_key<int64_t>);
  static_assert(pb::detail::pb_valid_map_key<uint32_t>);
  static_assert(pb::detail::pb_valid_map_key<uint64_t>);
  static_assert(pb::detail::pb_valid_map_key<bool>);
  static_assert(pb::detail::pb_valid_map_key<std::string>);
  static_assert(pb::detail::pb_valid_map_key<pb::sint32>);
  static_assert(pb::detail::pb_valid_map_key<pb::fixed64>);
  static_assert(!pb::detail::pb_valid_map_key<float>);
  static_assert(!pb::detail::pb_valid_map_key<double>);
  static_assert(!pb::detail::pb_valid_map_key<pb_test::status>);
  static_assert(!pb::detail::pb_valid_map_key<pb_test::sub_msg>);
  static_assert(!pb::detail::pb_valid_map_key<std::vector<std::byte>>);

  struct container_bundle {
    std::set<int32_t> int_set;
    std::set<std::string> str_set;
    std::unordered_set<int64_t> u_set;
    std::array<int32_t, 4> arr_varint;
    std::array<pb::fixed32, 3> arr_fixed;
    std::array<std::string, 3> arr_str;
    std::array<pb_test::sub_msg, 2> arr_sub;
    std::optional<std::array<int32_t, 2>> opt_arr;
    bool operator==(const container_bundle&) const = default;
  };

  container_bundle src{
      {10, 20, 30},
      {"alpha", "beta"},
      {100, 200},
      {1, -2, 300, 4},
      {pb::fixed32{11u}, pb::fixed32{22u}, pb::fixed32{33u}},
      {"one", "two", "three"},
      {pb_test::sub_msg{7, "s1"}, pb_test::sub_msg{8, "s2"}},
      std::array<int32_t, 2>{9, 10},
  };

  auto wire = to_pb(src);
  REQUIRE(wire.has_value());
  CHECK(wire->size() == pb_size(src));

  auto back = from_pb<container_bundle>(*wire);
  REQUIRE(back.has_value());
  CHECK(*back == src);

  // Unpacked wire decoding into std::set and std::array
  struct single_set_arr {
    std::set<int32_t> s;
    std::array<int32_t, 3> a;
  };
  // Field 1 varint 5, 10; Field 2 varint 1, 2, 3 (unpacked)
  auto unpacked = bytes_of({0x08, 0x05, 0x08, 0x0A, 0x10, 0x01, 0x10, 0x02, 0x10, 0x03});
  auto dec_unpacked = from_pb<single_set_arr>(unpacked);
  REQUIRE(dec_unpacked.has_value());
  CHECK(dec_unpacked->s == std::set<int32_t>{5, 10});
  CHECK(dec_unpacked->a == std::array<int32_t, 3>{1, 2, 3});

  // Overflowing std::array returns type_mismatch
  struct two_arr {
    std::array<int32_t, 2> a;
  };
  auto overflow_wire = bytes_of({0x0A, 0x03, 0x01, 0x02, 0x03});
  auto dec_overflow = from_pb<two_arr>(overflow_wire);
  REQUIRE(!dec_overflow.has_value());
  CHECK(dec_overflow.error().code == errc::type_mismatch);

  struct two_fixed_arr {
    std::array<pb::fixed32, 2> a;
  };
  struct three_fixed_msg {
    std::array<pb::fixed32, 3> a;
  };
  auto w3 = to_pb(three_fixed_msg{{pb::fixed32{1}, pb::fixed32{2}, pb::fixed32{3}}});
  REQUIRE(w3.has_value());
  auto dec_fixed_overflow = from_pb<two_fixed_arr>(*w3);
  REQUIRE(!dec_fixed_overflow.has_value());
  CHECK(dec_fixed_overflow.error().code == errc::type_mismatch);
}

TEST_CASE("pb recursive to_proto with nested messages, enums, aliases, and package") {
  const std::string full =
      pb::to_proto<pb_test::proto_parent>("ProtoParent", {.package = "demo.v1"});
  CHECK(full.find("syntax = \"proto3\";") != std::string::npos);
  CHECK(full.find("package demo.v1;") != std::string::npos);
  CHECK(full.find("message ProtoParent {") != std::string::npos);
  CHECK(full.find("repeated int32 tags = 6;") != std::string::npos);
  CHECK(full.find("repeated int32 bounds = 7;") != std::string::npos);
  CHECK(full.find("map<string, sub_msg> lookup = 5;") != std::string::npos);
  CHECK(full.find("enum status {") != std::string::npos);
  CHECK(full.find("  unknown = 0;") != std::string::npos);
  CHECK(full.find("  ok = 1;") != std::string::npos);
  CHECK(full.find("enum alias_code {") != std::string::npos);
  CHECK(full.find("  option allow_alias = true;") != std::string::npos);
  CHECK(full.find("  started = 1;") != std::string::npos);
  CHECK(full.find("  running = 1;") != std::string::npos);

  // Deduplication: `message sub_msg` is emitted only once even though
  // referenced by primary, extras, lookup, and payload.
  const auto first_sub = full.find("message sub_msg {");
  REQUIRE(first_sub != std::string::npos);
  CHECK(full.find("message sub_msg {", first_sub + 1) == std::string::npos);

  // Non-recursive mode suppresses nested message and enum definitions.
  const std::string shallow = pb::to_proto<pb_test::proto_parent>(
      "ProtoParent", {.package = "demo.v1", .recursive = false});
  CHECK(shallow.find("package demo.v1;") != std::string::npos);
  CHECK(shallow.find("message ProtoParent {") != std::string::npos);
  CHECK(shallow.find("message sub_msg {") == std::string::npos);
  CHECK(shallow.find("enum status {") == std::string::npos);

  // Self-referential recursive message terminates cleanly and emits once.
  const std::string tree_proto = pb::to_proto<pb_test::node>("node");
  const auto first_node = tree_proto.find("message node {");
  REQUIRE(first_node != std::string::npos);
  CHECK(tree_proto.find("message node {", first_node + 1) == std::string::npos);
  CHECK(tree_proto.find("  optional node next = 2;") != std::string::npos);

  // Single-root options, multi-root default, and multi-root options overloads.
  const std::string single_opts =
      pb::to_proto<pb_test::sub_msg>({.package = "demo.v1"});
  CHECK(single_opts.find("package demo.v1;") != std::string::npos);
  CHECK(single_opts.find("message sub_msg {") != std::string::npos);

  const std::string multi_default =
      pb::to_proto<pb_test::proto_parent, pb_test::sub_msg>();
  CHECK(multi_default.find("syntax = \"proto3\";") != std::string::npos);
  CHECK(multi_default.find("package ") == std::string::npos);
  CHECK(multi_default.find("message proto_parent {") != std::string::npos);
  CHECK(multi_default.find("message sub_msg {") != std::string::npos);

  const std::string bundle = pb::to_proto<
      pb_test::proto_parent, pb_test::sub_msg, pb_test::proto_parent>(
      {.package = "demo.v1"});
  CHECK(bundle.find("syntax = \"proto3\";") != std::string::npos);
  CHECK(bundle.find("package demo.v1;") != std::string::npos);
  auto check_once = [&](std::string_view needle) {
    const auto first = bundle.find(needle);
    REQUIRE(first != std::string::npos);
    CHECK(bundle.find(needle, first + 1) == std::string::npos);
  };
  check_once("message proto_parent {");
  check_once("message sub_msg {");
  check_once("enum status {");
  check_once("enum alias_code {");
}

TEST_CASE("pb custom_codec support across wire types and containers") {
  struct custom_envelope {
    pb_test::uuid16 id{};
    pb_test::millis_ts created_at{};
    pb_test::fixed_tag32 tag{};
    std::optional<pb_test::uuid16> opt_default_id{};
    std::vector<pb_test::uuid16> trail{};
    std::map<std::string, pb_test::millis_ts> checkpoints{};
    std::variant<std::monostate, pb_test::uuid16, pb_test::millis_ts> ext{};
    bool operator==(const custom_envelope&) const = default;
  };

  // Default values with is_default return empty wire for optional omission;
  // fixed_tag32 has no is_default so it always emits 5 bytes.
  custom_envelope defaults{};
  auto def_wire = to_pb(defaults);
  REQUIRE(def_wire.has_value());
  CHECK(def_wire->size() == 5u);

  const pb_test::uuid16 u1{{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}};
  const pb_test::uuid16 u2{{16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1}};
  custom_envelope src{
      u1,
      pb_test::millis_ts{1700000123456LL},
      pb_test::fixed_tag32{0x12345678u},
      pb_test::uuid16{},  // engaged optional even with default zero bytes
      {u1, u2},
      {{"t1", pb_test::millis_ts{-50}}, {"t2", pb_test::millis_ts{999}}},
      u2,
  };

  auto wire = to_pb(src);
  REQUIRE(wire.has_value());
  CHECK(wire->size() == pb_size(src));

  std::array<std::byte, 256> span_buf{};
  auto span_res = to_pb(src, std::span<std::byte>(span_buf));
  REQUIRE(span_res.has_value());
  CHECK(*span_res == wire->size());
  CHECK(std::string_view(reinterpret_cast<const char*>(span_buf.data()),
                         *span_res) == *wire);

  auto back = from_pb<custom_envelope>(*wire);
  REQUIRE(back.has_value());
  CHECK(*back == src);

  // Error propagation from custom_codec::write
  custom_envelope bad_src = src;
  bad_src.id.bytes[0] = 0xFFu;
  bad_src.id.bytes[15] = 0xFFu;
  auto bad_w = to_pb(bad_src);
  REQUIRE(!bad_w.has_value());
  CHECK(bad_w.error().code == errc::invalid_argument);
  CHECK(bad_w.error().message == "sentinel uuid rejected");

  // Error propagation from custom_codec::read (bad length & wire type mismatch)
  struct only_uuid {
    pb_test::uuid16 id{};
  };
  auto short_uuid_wire = bytes_of({0x0A, 0x04, 0x01, 0x02, 0x03, 0x04});
  auto bad_r = from_pb<only_uuid>(short_uuid_wire);
  REQUIRE(!bad_r.has_value());
  CHECK(bad_r.error().code == errc::type_mismatch);

  auto wrong_wt_wire = bytes_of({0x08, 0x01});
  auto bad_wt = from_pb<only_uuid>(wrong_wt_wire);
  REQUIRE(!bad_wt.has_value());
  CHECK(bad_wt.error().code == errc::wire_type_mismatch);

  // to_proto emits custom proto_type_name and does not expand custom structs
  const std::string schema = pb::to_proto<custom_envelope>("CustomEnvelope");
  CHECK(schema.find("  bytes id = 1;") != std::string::npos);
  CHECK(schema.find("  int64 created_at = 2;") != std::string::npos);
  CHECK(schema.find("  fixed32 tag = 3;") != std::string::npos);
  CHECK(schema.find("message uuid16") == std::string::npos);
  CHECK(schema.find("message millis_ts") == std::string::npos);
}
