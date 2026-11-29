#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "iguana/json.hpp"
#include "iguana/json5.hpp"

namespace json5_test {

enum class mode { fast = 0, safe = 1 };

struct config {
  std::string app_name;
  int32_t hex_val;
  int64_t neg_hex;
  double leading_dot;
  double trailing_dot;
  double plus_exp;
  double inf_val;
  double neg_inf_val;
  double nan_val;
  mode run_mode;
  std::vector<int> list;
  std::map<std::string, std::string> labels;
  std::optional<std::string> opt;
};

class custom_obj {
 public:
  custom_obj() = default;
  custom_obj(int v, std::string s) : val_(v), name_(std::move(s)) {}
  int val_{};
  std::string name_{};
};

struct custom_vec2 {
  double x{};
  double y{};
  bool operator==(const custom_vec2&) const = default;
};

}  // namespace json5_test

template <>
struct iguana::meta_config<json5_test::custom_obj> {
  static constexpr auto fields = std::make_tuple(
      iguana::field<&json5_test::custom_obj::val_>(
          iguana::alias<"$id_1">, iguana::required),
      iguana::field<&json5_test::custom_obj::name_>(
          iguana::alias<"non-ident key">));
};

template <>
struct iguana::custom_codec<json5_test::custom_vec2, iguana::json5::format> {
  static iguana::expected<void, iguana::error> write(
      const json5_test::custom_vec2& v, iguana::codec::string_sink& sink,
      const iguana::json5::write_options& opts) {
    (void)opts;
    sink.push_back('[');
    char b[64];
    auto [p1, e1] = std::to_chars(b, b + sizeof(b), v.x);
    (void)e1;
    sink.append(b, static_cast<size_t>(p1 - b));
    sink.push_back(',');
    auto [p2, e2] = std::to_chars(b, b + sizeof(b), v.y);
    (void)e2;
    sink.append(b, static_cast<size_t>(p2 - b));
    sink.push_back(']');
    return {};
  }

  static iguana::expected<void, iguana::error> read(
      json5_test::custom_vec2& v, iguana::codec::text_cursor& cur,
      const iguana::json5::read_options& opts) {
    std::array<double, 2> arr{};
    auto r = iguana::json::detail::read_json_value_ex<true, iguana::json5::format>(
        cur, arr, opts, 0);
    if (!r) return r;
    v.x = arr[0];
    v.y = arr[1];
    return {};
  }
};

using namespace iguana;

TEST_CASE("json5 parse comprehensive ES5.1 superset") {
  std::string_view input =
      "\xEF\xBB\xBF"
      "// leading BOM and line comment\n"
      "{\v\f\xC2\xA0"
      "  app_name: 'hello \\\nworld \\x41\\v\\0!', /* multi\nline comment */\n"
      "  hex_val: +0xCAFE,\n"
      "  neg_hex: -0X10,\n"
      "  leading_dot: .25,\n"
      "  trailing_dot: 5.,\n"
      "  plus_exp: +1.5e+2,\n"
      "  inf_val: +Infinity,\n"
      "  neg_inf_val: -Infinity,\n"
      "  nan_val: NaN,\n"
      "  run_mode: 'safe',\n"
      "  list: [1, 2, 3,],\n"
      "  labels: { $key: 'val\\'1', \\u006B2: 'v2', },\n"
      "  unknown_field: { nested: [ .5, 1., 0xff, -Infinity, NaN, ], },\n"
      "  opt: null,\n"
      "}\xE2\x80\xA8";

  auto res = from_json5<json5_test::config>(input);
  REQUIRE(res.has_value());
  CHECK(res->app_name == std::string("hello world A\v\0!", 16));
  CHECK(res->hex_val == 0xCAFE);
  CHECK(res->neg_hex == -16);
  CHECK(res->leading_dot == doctest::Approx(0.25));
  CHECK(res->trailing_dot == doctest::Approx(5.0));
  CHECK(res->plus_exp == doctest::Approx(150.0));
  CHECK(std::isinf(res->inf_val));
  CHECK(res->inf_val > 0);
  CHECK(std::isinf(res->neg_inf_val));
  CHECK(res->neg_inf_val < 0);
  CHECK(std::isnan(res->nan_val));
  CHECK(res->run_mode == json5_test::mode::safe);
  CHECK(res->list == std::vector<int>{1, 2, 3});
  CHECK(res->labels["$key"] == "val'1");
  CHECK(res->labels["k2"] == "v2");
  CHECK(!res->opt.has_value());
}

TEST_CASE("json5 writer options: unquoted keys, single quotes, trailing commas, NaN/Inf") {
  json5_test::custom_obj obj{42, "it's \"fine\""};
  auto j5 = to_json5(obj, {.pretty = true,
                           .indent = 2,
                           .unquoted_keys = true,
                           .trailing_commas = true,
                           .single_quotes = true});
  REQUIRE(j5.has_value());
  CHECK(j5->find("$id_1: 42,") != std::string::npos);
  CHECK(j5->find("'non-ident key': 'it\\'s \"fine\"',") != std::string::npos);

  auto back = from_json5<json5_test::custom_obj>(*j5);
  REQUIRE(back.has_value());
  CHECK(back->val_ == 42);
  CHECK(back->name_ == "it's \"fine\"");

  struct floats {
    double a;
    double b;
    double c;
  };
  floats f{std::numeric_limits<double>::quiet_NaN(),
           std::numeric_limits<double>::infinity(),
           -std::numeric_limits<double>::infinity()};
  auto f5 = serialize<json5::format>(f);
  REQUIRE(f5.has_value());
  CHECK(*f5 == "{a:NaN,b:Infinity,c:-Infinity}");

  auto f_back = deserialize<json5::format, floats>(*f5);
  REQUIRE(f_back.has_value());
  CHECK(std::isnan(f_back->a));
  CHECK(std::isinf(f_back->b));
  CHECK(f_back->b > 0);
  CHECK(std::isinf(f_back->c));
  CHECK(f_back->c < 0);

  CHECK(!to_json5(f, {.allow_nan_inf = false}).has_value());
}

TEST_CASE("json5 custom_codec, hex edge cases, and error reporting") {
  json5_test::custom_vec2 v{1.5, -2.5};
  auto s = serialize<json5::format>(v);
  REQUIRE(s.has_value());
  auto v2 = deserialize<json5::format, json5_test::custom_vec2>(*s);
  REQUIRE(v2.has_value());
  CHECK(*v2 == v);

  // Hex INT64_MIN & overflow checks
  int64_t i64 = 0;
  REQUIRE(from_json5(i64, "-0x8000000000000000").has_value());
  CHECK(i64 == std::numeric_limits<int64_t>::min());
  CHECK(from_json5(i64, "0x8000000000000000").error().code ==
        errc::number_out_of_range);

  uint32_t u32 = 0;
  CHECK(from_json5(u32, "-0x1").error().code == errc::number_out_of_range);
  CHECK(from_json5(u32, "0x1.0").error().code == errc::invalid_hex_number);
  CHECK(from_json5(u32, "0x").error().code == errc::invalid_hex_number);

  // NaN into integer rejected cleanly
  CHECK(from_json5(i64, "NaN").error().code == errc::invalid_number);

  // \0 followed by digit rejected
  std::string str;
  CHECK(from_json5(str, "'\\01'").error().code == errc::invalid_escape);

  // Unescaped newline in string rejected
  CHECK(from_json5(str, "'a\nb'").error().code == errc::unescaped_control_char);

  // Variant with hex / float / string
  std::variant<int, double, std::string> var;
  REQUIRE(from_json5(var, "0x2A").has_value());
  CHECK(std::get<int>(var) == 42);
  REQUIRE(from_json5(var, ".5").has_value());
  CHECK(std::get<double>(var) == doctest::Approx(0.5));
  REQUIRE(from_json5(var, "'hi'").has_value());
  CHECK(std::get<std::string>(var) == "hi");

  // Strict RFC 8259 JSON still rejects JSON5 syntax!
  int j_int = 0;
  CHECK(!from_json(j_int, "0x10").has_value());
  CHECK(!from_json(j_int, "+5").has_value());
}
