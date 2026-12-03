#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <array>
#include <cstdint>
#include <deque>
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

#include "iguana/core/attrs.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/pb/schema.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"

namespace test_ns {

struct empty_struct {};

struct point {
  int x;
  int y;
};

struct nested_inner {
  std::string label;
  double weight;
};

struct complex_aggregate {
  int id;
  std::string name;
  std::string_view sv;
  std::vector<int> vec;
  std::deque<double> deq;
  std::list<int> lst;
  std::map<std::string, int> mp;
  std::unordered_map<std::string, std::string> ump;
  std::set<int> st;
  std::optional<int> opt;
  std::variant<int, std::string, double> var;
  std::unique_ptr<int> uptr;
  std::shared_ptr<int> sptr;
  std::array<int, 3> arr;
  std::tuple<int, std::string> tup;
  std::pair<int, int> pr;
  nested_inner inner;
  int c_arr[2];
  int ___class;  // keyword escaping via leading ___
};

struct many_fields {
  int f00, f01, f02, f03, f04, f05, f06, f07, f08, f09;
  int f10, f11, f12, f13, f14, f15, f16, f17, f18, f19;
};

struct custom_tag_attr : refl::attr_tag {
  int tag_no;
};

class non_aggregate_user {
 public:
  non_aggregate_user() = default;
  non_aggregate_user(int id, std::string name, int secret)
      : id_(id), name_(std::move(name)), secret_(secret) {}

  int id_{};
  std::string name_{};
  int secret_{};
  bool ignored_{true};

  bool operator==(const non_aggregate_user&) const = default;
};

class intrusive_sample {
 public:
  intrusive_sample() = default;
  explicit intrusive_sample(int a, std::string b) : a_(a), b_(std::move(b)) {}

  int a() const { return a_; }
  const std::string& b() const { return b_; }

 private:
  friend struct refl::reflect_access;
  static constexpr auto refl_fields() noexcept {
    return std::make_tuple(
        refl::field<&intrusive_sample::a_>(refl::alias<"alpha">),
        refl::field<&intrusive_sample::b_>(iguana::binary));
  }

  int a_{0};
  std::string b_{};
};

enum class color { red = 0, green = 1, blue = 2 };

enum class sparse_status : int {
  ok = 200,
  not_found = 404,
  server_error = 500
};

enum class custom_named_enum { low = 1, high = 2 };

}  // namespace test_ns

template <>
struct refl::meta_config<test_ns::non_aggregate_user> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&test_ns::non_aggregate_user::id_>(
          refl::alias<"user_id">, refl::required,
          test_ns::custom_tag_attr{{}, 1}),
      refl::field<&test_ns::non_aggregate_user::name_>(
          refl::alias<"name">, test_ns::custom_tag_attr{{}, 2}),
      refl::field<&test_ns::non_aggregate_user::secret_>(
          refl::alias<"secret">),
      refl::field<&test_ns::non_aggregate_user::ignored_>(refl::skip));
};

template <>
struct refl::enum_config<test_ns::sparse_status> {
  static constexpr std::array values = {
      test_ns::sparse_status::ok, test_ns::sparse_status::not_found,
      test_ns::sparse_status::server_error};
};

template <>
struct refl::enum_config<test_ns::custom_named_enum> {
  static constexpr std::array entries = {
      std::pair{test_ns::custom_named_enum::low, std::string_view{"LOW"}},
      std::pair{test_ns::custom_named_enum::high, std::string_view{"HIGH"}},
  };
};

TEST_CASE("iguana expected integration and empty/simple aggregate reflection") {
  static_assert(refl::expected_void_like<iguana::expected<void, iguana::error>>);
  static_assert(!refl::reflectable<iguana::pb::sint32>);
  static_assert(!refl::reflectable<iguana::pb::fixed64>);

  static_assert(refl::reflectable<test_ns::empty_struct>);
  static_assert(refl::meta<test_ns::empty_struct>::count == 0);

  static_assert(refl::reflectable<test_ns::point>);
  static_assert(refl::meta<test_ns::point>::count == 2);
  static_assert(refl::meta<test_ns::point>::names[0] == "x");
  static_assert(refl::meta<test_ns::point>::names[1] == "y");
  static_assert(refl::meta<test_ns::point>::name_map.find("x") == 0);
  static_assert(refl::meta<test_ns::point>::name_map.find("y") == 1);
  static_assert(!refl::meta<test_ns::point>::name_map.find("z").has_value());

  test_ns::point pt{10, 20};
  CHECK(refl::meta<test_ns::point>::get<0>(pt) == 10);
  CHECK(refl::meta<test_ns::point>::get<1>(pt) == 20);

  int sum = 0;
  refl::for_each_field(pt, [&](auto& val, auto info) {
    sum += val;
    if (info.index == 0) CHECK(info.name == "x");
    if (info.index == 1) CHECK(info.name == "y");
  });
  CHECK(sum == 30);

  CHECK(refl::dispatch_by_name(pt, "y", [](auto& val) { val = 99; }));
  CHECK(pt.y == 99);
  CHECK(!refl::dispatch_by_name(pt, "missing", [](auto&) {}));
}

TEST_CASE("complex aggregate field counting and iguana::expected dispatch") {
  using M = refl::meta<test_ns::complex_aggregate>;
  static_assert(M::count == 19);
  static_assert(M::names[0] == "id");
  static_assert(M::names[10] == "var");
  static_assert(M::names[16] == "inner");
  static_assert(M::names[17] == "c_arr");
  static_assert(M::names[18] == "class");
  static_assert(M::field_info<18>::raw_name == "___class");

  test_ns::complex_aggregate obj{};
  obj.id = 7;
  obj.inner.label = "ok";
  obj.___class = 42;
  CHECK(M::get<0>(obj) == 7);
  CHECK(M::get<16>(obj).label == "ok");
  CHECK(M::get<18>(obj) == 42);

  size_t hint = 0;
  auto set_res = refl::dispatch_by_name_with_hint(
      obj, "class", hint,
      [&](auto& field, auto info) -> iguana::expected<void, iguana::error> {
        if constexpr (std::same_as<std::remove_cvref_t<decltype(field)>, int>) {
          field = 88;
        }
        CHECK(info.name == "class");
        return {};
      });
  REQUIRE(set_res.has_value());
  CHECK(*set_res == true);
  CHECK(obj.___class == 88);
  CHECK(hint == 0);  // last field wraps hint back to 0
}

TEST_CASE("large aggregate > 12 fields uses open-addressing hash map") {
  using M = refl::meta<test_ns::many_fields>;
  static_assert(M::count == 20);
  static_assert(decltype(M::name_map)::use_hash);
  static_assert(M::name_map.find("f00") == 0);
  static_assert(M::name_map.find("f19") == 19);

  test_ns::many_fields m{};
  for (size_t i = 0; i < M::count; ++i) {
    CHECK(refl::dispatch_by_index(m, i, [i](auto& f) {
      f = static_cast<int>(i * 10);
    }));
  }
  CHECK(m.f00 == 0);
  CHECK(m.f15 == 150);
  CHECK(m.f19 == 190);
  CHECK(!refl::dispatch_by_index(m, 20, [](auto&) {}));
}

TEST_CASE("non-aggregate meta_config with alias, skip, required, custom attrs") {
  static_assert(!std::is_aggregate_v<test_ns::non_aggregate_user>);
  static_assert(refl::reflectable<test_ns::non_aggregate_user>);

  using M = refl::meta<test_ns::non_aggregate_user>;
  static_assert(M::count == 3);
  static_assert(M::names[0] == "user_id");
  static_assert(M::names[1] == "name");
  static_assert(M::names[2] == "secret");

  using F0 = M::field_info<0>;
  static_assert(F0::is_required);
  static_assert(F0::raw_name == "id_");
  static_assert(F0::has_attr<test_ns::custom_tag_attr>);
  static_assert(F0::get_attr<test_ns::custom_tag_attr>().tag_no == 1);

  using F1 = M::field_info<1>;
  static_assert(!F1::is_required);
  static_assert(F1::get_attr<test_ns::custom_tag_attr>().tag_no == 2);

  test_ns::non_aggregate_user u{1, "alice", 42};
  CHECK(M::get<0>(u) == 1);
  CHECK(M::get<1>(u) == "alice");

  size_t hint = 0;
  auto r1 = refl::dispatch_by_name_with_hint(
      u, "user_id", hint, [](auto& field, auto) {
        if constexpr (std::same_as<std::remove_cvref_t<decltype(field)>, int>) {
          field = 101;
        }
      });
  CHECK(r1 == true);
  CHECK(hint == 1);

  auto r2 = refl::dispatch_by_name_with_hint(
      u, "name", hint, [](auto& field, auto) {
        if constexpr (std::same_as<std::remove_cvref_t<decltype(field)>,
                                   std::string>) {
          field = "bob";
        }
      });
  CHECK(r2 == true);
  CHECK(hint == 2);

  CHECK(u.id_ == 101);
  CHECK(u.name_ == "bob");
  CHECK(!refl::dispatch_by_name(u, "ignored_", [](auto&) {}));
}

TEST_CASE("intrusive reflect_access and iguana::binary attribute") {
  static_assert(refl::has_intrusive_meta<test_ns::intrusive_sample>);
  static_assert(refl::reflectable<test_ns::intrusive_sample>);
  using M = refl::meta<test_ns::intrusive_sample>;
  static_assert(M::count == 2);
  static_assert(M::names[0] == "alpha");
  static_assert(M::names[1] == "b_");
  static_assert(M::field_info<1>::has_attr<iguana::binary_t>);

  test_ns::intrusive_sample s;
  CHECK(refl::dispatch_by_name(s, "alpha", [](auto& f) {
    if constexpr (std::same_as<std::remove_cvref_t<decltype(f)>, int>) {
      f = 55;
    }
  }));
  CHECK(refl::dispatch_by_name(s, "b_", [](auto& f) {
    if constexpr (std::same_as<std::remove_cvref_t<decltype(f)>, std::string>) {
      f = "priv";
    }
  }));
  CHECK(s.a() == 55);
  CHECK(s.b() == "priv");
}

TEST_CASE("enum reflection auto, sparse config, and custom entries") {
  static_assert(refl::enum_to_name(test_ns::color::red) == "red");
  static_assert(refl::enum_to_name(test_ns::color::blue) == "blue");
  static_assert(refl::name_to_enum<test_ns::color>("green") ==
                test_ns::color::green);
  static_assert(!refl::name_to_enum<test_ns::color>("yellow").has_value());

  static_assert(refl::enum_to_name(test_ns::sparse_status::not_found) ==
                "not_found");
  static_assert(refl::name_to_enum<test_ns::sparse_status>("server_error") ==
                test_ns::sparse_status::server_error);
  CHECK(!refl::enum_to_name(static_cast<test_ns::sparse_status>(999))
             .has_value());

  static_assert(refl::enum_to_name(test_ns::custom_named_enum::low) == "LOW");
  static_assert(refl::name_to_enum<test_ns::custom_named_enum>("HIGH") ==
                test_ns::custom_named_enum::high);
}

TEST_CASE("type_name reflection") {
  static_assert(refl::type_name<int>() == "int");
  static_assert(refl::type_name<test_ns::point>() == "test_ns::point");
  CHECK(refl::type_name<test_ns::point>() == "test_ns::point");
}
