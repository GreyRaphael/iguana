#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <array>
#include <cstdint>
#include <deque>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <variant>
#include <vector>
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
#include <stdexcept>
#endif

#include "iguana/json.hpp"

namespace json_test {

enum class role { admin = 0, editor = 1, guest = 2 };

struct address {
  std::string city;
  int zip;
  bool operator==(const address&) const = default;
};

struct empty_obj {};

struct profile {
  int64_t id;
  double score;
  bool active;
  char tag;
  role kind;
  std::string name;
  std::optional<std::string> nickname;
  std::vector<int> scores;
  std::map<std::string, int> attrs;
  std::tuple<int, bool, std::string> meta_tuple;
  std::array<int, 3> fixed;
  std::variant<int, double, std::string> extra;
  address addr;
};

struct big_record {
  int f00, f01, f02, f03, f04, f05, f06, f07, f08, f09;
  int f10, f11, f12, f13, f14, f15, f16, f17, f18, f19;
  bool operator==(const big_record&) const = default;
};

class account {
 public:
  account() = default;
  account(int id, std::string email, int internal_rev)
      : id_(id), email_(std::move(email)), internal_rev_(internal_rev) {}

  int id_{};
  std::string email_{};
  int internal_rev_{99};

  bool operator==(const account&) const = default;
};

struct custom_point {
  int x;
  int y;
  bool operator==(const custom_point&) const = default;
};

struct sv_holder {
  std::string_view key;
  std::string_view val;
};

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
struct valueless_box {
  int x{0};
  valueless_box() = default;
  explicit valueless_box(int v) : x(v) {
    if (v < 0) throw std::runtime_error("boom");
  }
  valueless_box(const valueless_box&) = default;
  valueless_box(valueless_box&& o) noexcept(false) : x(o.x) {}
  valueless_box& operator=(const valueless_box&) = default;
  valueless_box& operator=(valueless_box&&) noexcept(false) = default;
};
#endif

}  // namespace json_test

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
template <>
struct refl::meta_config<json_test::valueless_box> {
  static constexpr auto fields =
      std::make_tuple(refl::field<&json_test::valueless_box::x>());
};
#endif

template <>
struct refl::meta_config<json_test::account> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&json_test::account::id_>(refl::alias<"account_id">,
                                            refl::required),
      refl::field<&json_test::account::email_>(refl::alias<"email">,
                                               refl::required),
      refl::field<&json_test::account::internal_rev_>(refl::skip));
};

template <>
struct iguana::custom_codec<json_test::custom_point, iguana::json::format> {
  static iguana::expected<void, iguana::error> write(
      const json_test::custom_point& v, iguana::codec::string_sink& sink,
      const iguana::json::write_options& opts) {
    (void)opts;
    sink.push_back('"');
    char buf[64];
    auto [p1, ec1] = std::to_chars(buf, buf + sizeof(buf), v.x);
    (void)ec1;
    sink.append(buf, static_cast<size_t>(p1 - buf));
    sink.push_back(',');
    auto [p2, ec2] = std::to_chars(buf, buf + sizeof(buf), v.y);
    (void)ec2;
    sink.append(buf, static_cast<size_t>(p2 - buf));
    sink.push_back('"');
    return {};
  }

  static iguana::expected<void, iguana::error> read(
      json_test::custom_point& v, iguana::codec::text_cursor& cur,
      const iguana::json::read_options&) {
    std::string tmp;
    auto s = iguana::json::detail::scan_json_string(cur, tmp);
    if (!s) {
      return iguana::unexpected<iguana::error>(s.error());
    }
    const auto comma = s->first.find(',');
    if (comma == std::string_view::npos) {
      return cur.make_err(iguana::errc::invalid_argument, "expected x,y");
    }
    auto r1 = iguana::detail::from_chars_exact(s->first.substr(0, comma), v.x);
    if (!r1) return r1;
    return iguana::detail::from_chars_exact(s->first.substr(comma + 1), v.y);
  }
};

using namespace iguana;

TEST_CASE("json scalar and container roundtrip") {
  json_test::profile src{
      -1234567890123LL,
      3.14159,
      true,
      'Z',
      json_test::role::editor,
      "long string without escapes 0123456789 世界",
      std::string("nick"),
      {1, 2, 3, 4},
      {{"alpha", 1}, {"beta", 2}},
      {7, false, "tup"},
      {10, 20, 30},
      std::string("variant_str"),
      {"Beijing", 100080}};

  auto jres = to_json(src);
  REQUIRE(jres.has_value());

  auto dst = from_json<json_test::profile>(*jres);
  REQUIRE(dst.has_value());
  CHECK(dst->id == src.id);
  CHECK(dst->score == doctest::Approx(src.score));
  CHECK(dst->active == src.active);
  CHECK(dst->tag == src.tag);
  CHECK(dst->kind == src.kind);
  CHECK(dst->name == src.name);
  CHECK(dst->nickname == src.nickname);
  CHECK(dst->scores == src.scores);
  CHECK(dst->attrs == src.attrs);
  CHECK(dst->meta_tuple == src.meta_tuple);
  CHECK(dst->fixed == src.fixed);
  CHECK(std::get<std::string>(dst->extra) == "variant_str");
  CHECK(dst->addr == src.addr);

  // Pretty print + roundtrip
  auto pretty = to_json(src, {.pretty = true, .indent = 4});
  REQUIRE(pretty.has_value());
  CHECK(pretty->find('\n') != std::string::npos);
  auto dst2 = from_json<json_test::profile>(*pretty);
  REQUIRE(dst2.has_value());
  CHECK(dst2->addr == src.addr);
  CHECK(dst2->scores == src.scores);
}

TEST_CASE("json smart pointers, optional null, set, deque, list, pair") {
  struct bag {
    std::unique_ptr<int> up;
    std::shared_ptr<std::string> sp;
    std::optional<int> empty_opt;
    std::set<int> s;
    std::deque<int> d;
    std::list<std::string> l;
    std::pair<int, std::string> p;
    std::map<int, std::string> imap;
    int c_arr[2];
  };

  bag b{std::make_unique<int>(42),
        std::make_shared<std::string>("shared"),
        std::nullopt,
        {3, 1, 2},
        {9, 8},
        {"a", "b"},
        {10, "ten"},
        {{1, "one"}, {2, "two"}},
        {100, 200}};

  auto s = to_json(b);
  REQUIRE(s.has_value());
  auto out = from_json<bag>(*s);
  REQUIRE(out.has_value());
  REQUIRE(out->up != nullptr);
  CHECK(*out->up == 42);
  REQUIRE(out->sp != nullptr);
  CHECK(*out->sp == "shared");
  CHECK(!out->empty_opt.has_value());
  CHECK(out->s == b.s);
  CHECK(out->d == b.d);
  CHECK(out->l == b.l);
  CHECK(out->p == b.p);
  CHECK(out->imap == b.imap);
  CHECK(out->c_arr[0] == 100);
  CHECK(out->c_arr[1] == 200);

  // Null into smart ptr / optional clears pre-existing values
  bag pre{std::make_unique<int>(99), std::make_shared<std::string>("x"), 7, {}, {}, {}, {}, {}, {}};
  REQUIRE(from_json(pre, R"({"up":null,"sp":null,"empty_opt":null,"s":[],"d":[],"l":[],"p":[0,""],"imap":{},"c_arr":[1,2]})").has_value());
  CHECK(pre.up == nullptr);
  CHECK(pre.sp == nullptr);
  CHECK(!pre.empty_opt.has_value());
}

TEST_CASE("json string escapes, unicode surrogate pairs, and string_view") {
  struct texts {
    std::string a;
    std::string b;
  };
  texts src{"line1\nline2\t\"quoted\"\\slash\x01", "中文😀emoji"};

  auto escaped_ascii = to_json(src, {.escape_unicode = true});
  REQUIRE(escaped_ascii.has_value());
  CHECK(escaped_ascii->find("\\u4e2d") != std::string::npos);
  CHECK(escaped_ascii->find("\\ud83d\\ude00") != std::string::npos);

  auto back = from_json<texts>(*escaped_ascii);
  REQUIRE(back.has_value());
  CHECK(back->a == src.a);
  CHECK(back->b == src.b);

  // Zero-copy string_view
  json_test::sv_holder sv_ok{};
  REQUIRE(from_json(sv_ok, R"({"key":"plain_k","val":"plain_v"})").has_value());
  CHECK(sv_ok.key == "plain_k");
  CHECK(sv_ok.val == "plain_v");

  json_test::sv_holder sv_esc{};
  auto esc_err = from_json(sv_esc, R"({"key":"plain_k","val":"has\nnewline"})");
  CHECK(!esc_err.has_value());
  CHECK(esc_err.error().code == errc::invalid_escape);
}

TEST_CASE("json empty struct, shuffled 20-field struct, and buffer reuse") {
  json_test::empty_obj e{};
  auto es = to_json(e);
  REQUIRE(es.has_value());
  CHECK(*es == "{}");
  CHECK(from_json<json_test::empty_obj>("{}").has_value());

  json_test::big_record r{0,  1,  2,  3,  4,  5,  6,  7,  8,  9,
                          10, 11, 12, 13, 14, 15, 16, 17, 18, 19};
  auto js = to_json(r);
  REQUIRE(js.has_value());
  auto r_seq = from_json<json_test::big_record>(*js);
  REQUIRE(r_seq.has_value());
  CHECK(*r_seq == r);

  // Shuffled key order
  std::string_view shuffled =
      R"({"f19":19,"f05":5,"f00":0,"f12":12,"f01":1,"f18":18,"f02":2,"f17":17,"f03":3,"f16":16,"f04":4,"f15":15,"f06":6,"f14":14,"f07":7,"f13":13,"f08":8,"f11":11,"f09":9,"f10":10})";
  auto r_shuf = from_json<json_test::big_record>(shuffled);
  REQUIRE(r_shuf.has_value());
  CHECK(*r_shuf == r);

  // Appending to existing buffer
  std::string buf = "prefix:";
  REQUIRE(to_json(json_test::address{"Shanghai", 200000}, buf).has_value());
  CHECK(buf == R"(prefix:{"city":"Shanghai","zip":200000})");
}

TEST_CASE("json non-aggregate meta_config, required fields, and custom_codec") {
  json_test::account acc{7, "a@b.com", 42};
  auto js = to_json(acc);
  REQUIRE(js.has_value());
  CHECK(*js == R"({"account_id":7,"email":"a@b.com"})");

  auto back = from_json<json_test::account>(*js);
  REQUIRE(back.has_value());
  CHECK(back->id_ == 7);
  CHECK(back->email_ == "a@b.com");
  CHECK(back->internal_rev_ == 99);  // skipped field retains default

  // Missing required field
  auto missing = from_json<json_test::account>(R"({"account_id":7})");
  CHECK(!missing.has_value());
  CHECK(missing.error().code == errc::missing_required_field);
  CHECK(missing.error().message == "email");

  // Generic serialize/deserialize + custom_codec
  json_test::custom_point pt{11, -22};
  auto cpt_js = serialize<json::format>(pt);
  REQUIRE(cpt_js.has_value());
  CHECK(*cpt_js == "\"11,-22\"");
  auto cpt_back = deserialize<json::format, json_test::custom_point>(*cpt_js);
  REQUIRE(cpt_back.has_value());
  CHECK(*cpt_back == pt);
}

TEST_CASE("json options: comments, trailing commas, unknown fields, max_depth, nan") {
  json_test::address a{};

  // Comments & trailing commas
  std::string_view jsonc = R"({
    // line comment
    "city": "Hangzhou", /* block comment */
    "unknown_nested": {"k": [1, 2, true, null]},
    "zip": 310000,
  })";
  CHECK(!from_json(a, jsonc).has_value());  // disabled by default
  REQUIRE(from_json(a, jsonc,
                    {.allow_unknown_fields = true,
                     .allow_comments = true,
                     .allow_trailing_commas = true})
              .has_value());
  CHECK(a.city == "Hangzhou");
  CHECK(a.zip == 310000);

  // Strict unknown field rejection
  auto unk = from_json<json_test::address>(
      R"({"city":"X","extra":1,"zip":1})", {.allow_unknown_fields = false});
  CHECK(!unk.has_value());
  CHECK(unk.error().code == errc::unknown_field);

  // Max depth exceeded
  std::vector<std::vector<std::vector<int>>> deep;
  auto depth_err = from_json(deep, "[[[1]]]", {.max_depth = 2});
  CHECK(!depth_err.has_value());
  CHECK(depth_err.error().code == errc::max_depth_exceeded);

  // NaN / Inf handling
  double nan_v = std::numeric_limits<double>::quiet_NaN();
  CHECK(!to_json(nan_v).has_value());
  auto nan_null = to_json(nan_v, {.allow_nan_inf_as_null = true});
  REQUIRE(nan_null.has_value());
  CHECK(*nan_null == "null");
}

TEST_CASE("json variant and strict RFC 8259 errors with offsets") {
  std::variant<std::monostate, int, double, std::string> v;
  REQUIRE(from_json(v, "null").has_value());
  CHECK(std::holds_alternative<std::monostate>(v));
  REQUIRE(from_json(v, "42").has_value());
  CHECK(std::get<int>(v) == 42);
  REQUIRE(from_json(v, "3.5").has_value());
  CHECK(std::get<double>(v) == doctest::Approx(3.5));
  REQUIRE(from_json(v, R"("hi")").has_value());
  CHECK(std::get<std::string>(v) == "hi");

  int n = 0;
  CHECK(from_json(n, "01").error().code == errc::invalid_number);
  CHECK(from_json(n, "+1").error().code == errc::invalid_number);
  CHECK(from_json(n, "1.").error().code == errc::invalid_number);

  double d = 0.0;
  CHECK(from_json(d, ".5").error().code == errc::invalid_number);
  CHECK(from_json(d, "1e").error().code == errc::invalid_number);

  std::string s;
  CHECK(from_json(s, "\"a\nb\"").error().code == errc::unescaped_control_char);
  CHECK(from_json(s, "\"\\uD800\"").error().code == errc::invalid_unicode_escape);

  auto trail = from_json<json_test::address>(R"({"city":"A","zip":1} extra)");
  CHECK(!trail.has_value());
  CHECK(trail.error().code == errc::trailing_characters);
  CHECK(trail.error().offset == 21);
}

TEST_CASE("json write failure rolls back partial output buffer") {
  struct partial_bad {
    std::string long_text;
    double val;
  };
  partial_bad item{std::string(700, 'x'),
                   std::numeric_limits<double>::quiet_NaN()};
  std::string out = "prefix:";
  auto res = to_json(item, out);
  CHECK(!res.has_value());
  CHECK(res.error().code == errc::invalid_number);
  CHECK(out == "prefix:");
}

TEST_CASE("json vector<bool> roundtrip") {
  const std::vector<bool> src{true, false, true};
  auto js = to_json(src);
  REQUIRE(js.has_value());
  CHECK(*js == "[true,false,true]");
  auto back = from_json<std::vector<bool>>(*js);
  REQUIRE(back.has_value());
  CHECK(*back == src);
}

TEST_CASE("json variant fatal error preservation and valueless handling") {
  std::variant<std::vector<int>, std::vector<std::string>> v;
  auto res = from_json(v, "[[1]]", {.max_depth = 0});
  REQUIRE(!res.has_value());
  CHECK(res.error().code == errc::max_depth_exceeded);

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
  std::variant<int, json_test::valueless_box> valueless(1);
  try {
    valueless.emplace<1>(-1);
  }
  catch (const std::runtime_error&) {
  }
  REQUIRE(valueless.valueless_by_exception());
  auto wres = to_json(valueless);
  REQUIRE(!wres.has_value());
  CHECK(wres.error().code == errc::invalid_argument);
#endif
}
