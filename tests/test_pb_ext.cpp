#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "iguana/pb/delimited.hpp"
#include "iguana/pb/wkt.hpp"

namespace pb_ext_test {

struct task_event {
  int32_t id{};
  std::string label{};
  iguana::pb::wkt::timestamp created_at{};
  iguana::pb::wkt::duration timeout{};
  iguana::pb::wkt::any payload{};
  iguana::pb::wkt::field_mask mask{};
  std::optional<iguana::pb::wkt::int32_value> retry_limit{};
  iguana::pb::wkt::empty marker{};
  bool operator==(const task_event&) const = default;
};

struct inner_item {
  int32_t code{};
  std::string name{};
  bool operator==(const inner_item&) const = default;
};

struct all_wrappers {
  std::optional<iguana::pb::wkt::double_value> d;
  std::optional<iguana::pb::wkt::float_value> f;
  std::optional<iguana::pb::wkt::int64_value> i64;
  std::optional<iguana::pb::wkt::uint64_value> u64;
  std::optional<iguana::pb::wkt::int32_value> i32;
  std::optional<iguana::pb::wkt::uint32_value> u32;
  std::optional<iguana::pb::wkt::bool_value> b;
  std::optional<iguana::pb::wkt::string_value> s;
  std::optional<iguana::pb::wkt::bytes_value> by;
  bool operator==(const all_wrappers&) const = default;
};

std::string bytes_of(std::initializer_list<uint8_t> list) {
  std::string s;
  s.reserve(list.size());
  for (uint8_t b : list) {
    s.push_back(static_cast<char>(b));
  }
  return s;
}

}  // namespace pb_ext_test

using namespace iguana;

TEST_CASE("pb wkt empty, timestamp, duration validation and chrono conversion") {
  // Empty
  {
    pb::wkt::empty e{};
    auto wire = to_pb(e);
    REQUIRE(wire.has_value());
    CHECK(wire->empty());
    auto back = from_pb<pb::wkt::empty>(*wire);
    REQUIRE(back.has_value());
    CHECK(*back == e);
  }

  // Timestamp validity and negative epoch floor semantics
  {
    const pb::wkt::timestamp ts{1700000000LL, 123456789};
    CHECK(ts.is_valid());
    auto wire = to_pb(ts);
    REQUIRE(wire.has_value());
    auto back = from_pb<pb::wkt::timestamp>(*wire);
    REQUIRE(back.has_value());
    CHECK(*back == ts);

    using sys_ms = std::chrono::sys_time<std::chrono::milliseconds>;
    const sys_ms pre_epoch{std::chrono::milliseconds{-1500}};
    const auto ts_neg = pb::wkt::timestamp::from_sys_time(pre_epoch);
    CHECK(ts_neg.seconds == -2);
    CHECK(ts_neg.nanos == 500000000);
    CHECK(ts_neg.is_valid());
    CHECK(ts_neg.to_sys_time<std::chrono::milliseconds>() == pre_epoch);

    CHECK(!pb::wkt::timestamp{0, -1}.is_valid());
    CHECK(!pb::wkt::timestamp{0, 1000000000}.is_valid());
    CHECK(!pb::wkt::timestamp{pb::wkt::timestamp::min_seconds - 1, 0}.is_valid());
    CHECK(!pb::wkt::timestamp{pb::wkt::timestamp::max_seconds + 1, 0}.is_valid());
  }

  // Duration validity and negative chrono roundtrip
  {
    const auto neg_dur = pb::wkt::duration::from_chrono(
        std::chrono::milliseconds{-1500});
    CHECK(neg_dur.seconds == -1);
    CHECK(neg_dur.nanos == -500000000);
    CHECK(neg_dur.is_valid());
    CHECK(neg_dur.to_chrono<std::chrono::milliseconds>() ==
          std::chrono::milliseconds{-1500});

    auto wire = to_pb(neg_dur);
    REQUIRE(wire.has_value());
    auto back = from_pb<pb::wkt::duration>(*wire);
    REQUIRE(back.has_value());
    CHECK(*back == neg_dur);

    // Mismatched signs are invalid per duration.proto
    CHECK(!pb::wkt::duration{1, -1}.is_valid());
    CHECK(!pb::wkt::duration{-1, 1}.is_valid());
    CHECK(!pb::wkt::duration{pb::wkt::duration::max_seconds + 1, 0}.is_valid());
  }
}

TEST_CASE("pb wkt any, field_mask, wrappers, and recursive to_proto") {
  // Any pack/unpack
  {
    pb_ext_test::inner_item item{42, "hello"};
    pb::wkt::any a{};
    REQUIRE(a.pack(item).has_value());
    CHECK(a.type_url == "type.googleapis.com/inner_item");
    CHECK(a.is_type("inner_item"));

    auto wire = to_pb(a, pb::write_options{.validate_utf8 = true});
    REQUIRE(wire.has_value());
    auto back = from_pb<pb::wkt::any>(*wire, {.validate_utf8 = true});
    REQUIRE(back.has_value());
    CHECK(back->is_type("inner_item"));
    auto unpacked = back->unpack<pb_ext_test::inner_item>();
    REQUIRE(unpacked.has_value());
    CHECK(*unpacked == item);

    // Custom type URL and arbitrary binary value preserved under validate_utf8
    pb::wkt::any a2{};
    REQUIRE(a2.pack(item, "example.com/custom.InnerItem").has_value());
    CHECK(a2.type_url == "example.com/custom.InnerItem");
    CHECK(a2.type_name() == "custom.InnerItem");
    a2.value = std::string("\xFF\x00\xFE\x80", 4);
    auto w2 = to_pb(a2, pb::write_options{.validate_utf8 = true});
    REQUIRE(w2.has_value());
    auto b2 = from_pb<pb::wkt::any>(*w2, {.validate_utf8 = true});
    REQUIRE(b2.has_value());
    CHECK(*b2 == a2);
  }

  // All 9 wrapper types including zero-value preservation in optional
  {
    pb_ext_test::all_wrappers src{
        pb::wkt::double_value{0.0},
        pb::wkt::float_value{1.5f},
        pb::wkt::int64_value{-100},
        pb::wkt::uint64_value{200u},
        pb::wkt::int32_value{0},
        pb::wkt::uint32_value{300u},
        pb::wkt::bool_value{false},
        pb::wkt::string_value{""},
        pb::wkt::bytes_value{std::string("\x00\xFF\x80", 3)},
    };
    auto wire = to_pb(src, pb::write_options{.validate_utf8 = true});
    REQUIRE(wire.has_value());
    auto back = from_pb<pb_ext_test::all_wrappers>(*wire, {.validate_utf8 = true});
    REQUIRE(back.has_value());
    CHECK(*back == src);

    // Exact wire encoding for optional<int32_value{0}> on field 1: 0A 00
    struct opt_i32_msg {
      std::optional<pb::wkt::int32_value> val;
    };
    auto zero_w = to_pb(opt_i32_msg{pb::wkt::int32_value{0}});
    REQUIRE(zero_w.has_value());
    CHECK(*zero_w == pb_ext_test::bytes_of({0x0A, 0x00}));

    auto null_w = to_pb(opt_i32_msg{std::nullopt});
    REQUIRE(null_w.has_value());
    CHECK(null_w->empty());
  }

  // Composite event + to_proto recursive export
  {
    pb_ext_test::task_event ev{};
    ev.id = 7;
    ev.label = "deploy";
    ev.created_at = {1700000000LL, 500};
    ev.timeout = {30, 0};
    REQUIRE(ev.payload.pack(pb_ext_test::inner_item{1, "ok"}).has_value());
    ev.mask.paths = {"id", "label"};
    ev.retry_limit = pb::wkt::int32_value{0};

    auto wire = to_pb(ev);
    REQUIRE(wire.has_value());
    auto back = from_pb<pb_ext_test::task_event>(*wire);
    REQUIRE(back.has_value());
    CHECK(*back == ev);

    const std::string schema = pb::to_proto<pb_ext_test::task_event>("TaskEvent");
    CHECK(schema.find("message Timestamp {") != std::string::npos);
    CHECK(schema.find("message Duration {") != std::string::npos);
    CHECK(schema.find("message Any {") != std::string::npos);
    CHECK(schema.find("message FieldMask {") != std::string::npos);
    CHECK(schema.find("message Int32Value {") != std::string::npos);
    CHECK(schema.find("message Empty {") != std::string::npos);
  }
}

TEST_CASE("pb length-delimited memory and stream framing") {
  const pb_ext_test::inner_item m1{1, "alpha"};
  const pb_ext_test::inner_item m2{};  // 0-byte empty message frame
  const pb_ext_test::inner_item m3{999, std::string(70000, 'Z')};  // > 65536 chunk

  // Memory framing
  {
    std::string frames;
    REQUIRE(pb::to_pb_delimited(m1, frames).has_value());
    REQUIRE(pb::to_pb_delimited(m2, frames).has_value());
    REQUIRE(pb::to_pb_delimited(m3, frames).has_value());

    std::string_view cursor(frames);
    auto d1 = pb::from_pb_delimited<pb_ext_test::inner_item>(cursor);
    REQUIRE(d1.has_value());
    CHECK(*d1 == m1);

    auto d2 = pb::from_pb_delimited<pb_ext_test::inner_item>(cursor);
    REQUIRE(d2.has_value());
    CHECK(*d2 == m2);

    auto d3 = pb::from_pb_delimited<pb_ext_test::inner_item>(cursor);
    REQUIRE(d3.has_value());
    CHECK(*d3 == m3);
    CHECK(cursor.empty());

    // Empty input returns truncated_data
    auto d_eof = pb::from_pb_delimited<pb_ext_test::inner_item>(cursor);
    REQUIRE(!d_eof.has_value());
    CHECK(d_eof.error().code == errc::truncated_data);

    // Invalid UTF-8 under validate_utf8 preserves output buffer
    const pb_ext_test::inner_item bad_utf8{5, std::string("\xFF\xFE", 2)};
    const size_t orig_len = frames.size();
    auto bad_w = pb::to_pb_delimited(bad_utf8, frames, {.validate_utf8 = true});
    REQUIRE(!bad_w.has_value());
    CHECK(bad_w.error().code == errc::invalid_utf8);
    CHECK(frames.size() == orig_len);
  }

  // Stream framing
  {
    std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
    REQUIRE(pb::write_pb_delimited(ss, m1).has_value());
    REQUIRE(pb::write_pb_delimited(ss, m2).has_value());
    REQUIRE(pb::write_pb_delimited(ss, m3).has_value());

    std::vector<pb_ext_test::inner_item> decoded;
    while (true) {
      pb_ext_test::inner_item item{};
      auto r = pb::read_pb_delimited(ss, item);
      REQUIRE(r.has_value());
      if (!*r) {
        break;
      }
      decoded.push_back(std::move(item));
    }
    REQUIRE(decoded.size() == 3u);
    CHECK(decoded[0] == m1);
    CHECK(decoded[1] == m2);
    CHECK(decoded[2] == m3);
  }

  // Stream error handling: truncated varint, huge claimed length on short stream,
  // max_message_size, varint overflow
  {
    std::istringstream s_trunc_var(pb_ext_test::bytes_of({0x80}),
                                   std::ios::binary);
    pb_ext_test::inner_item out{};
    auto r1 = pb::read_pb_delimited(s_trunc_var, out);
    REQUIRE(!r1.has_value());
    CHECK(r1.error().code == errc::truncated_data);

    // Claims ~268 MB frame length, but stream only has 3 payload bytes ->
    // must fail cleanly with truncated_data without attempting 268 MB alloc.
    std::istringstream s_huge_short(
        pb_ext_test::bytes_of({0xFF, 0xFF, 0xFF, 0x7F, 0x08, 0x01, 0x02}),
        std::ios::binary);
    auto r2 = pb::read_pb_delimited(s_huge_short, out);
    REQUIRE(!r2.has_value());
    CHECK(r2.error().code == errc::truncated_data);

    // max_message_size rejection
    auto frame = pb::to_pb_delimited(m1);
    REQUIRE(frame.has_value());
    std::istringstream s_limit(*frame, std::ios::binary);
    auto r3 = pb::read_pb_delimited(s_limit, out, {.max_message_size = 2});
    REQUIRE(!r3.has_value());
    CHECK(r3.error().code == errc::buffer_overflow);

    // 10th varint byte overflow
    std::istringstream s_vovf(
        pb_ext_test::bytes_of(
            {0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x02}),
        std::ios::binary);
    auto r4 = pb::read_pb_delimited(s_vovf, out);
    REQUIRE(!r4.has_value());
    CHECK(r4.error().code == errc::varint_overflow);
  }
}
