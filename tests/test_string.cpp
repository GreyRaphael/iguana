#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "iguana/string.hpp"

namespace string_test {

enum class Color { Red = 0, Green = 1, Blue = 2 };

enum LegacyMode { ModeFast = 1, ModeSafe = 2 };

enum LegacyCode : int { CodeErr = -1, CodeOk = 0, CodeRetry = 2 };

struct LegacyEnumHolder {
  LegacyMode mode;
  LegacyMode unmapped_mode;
  LegacyCode code;
  LegacyCode unmapped_code;
};

struct Inner {
  std::string label;
  int count;
};

inline void sample_fn(int) {}

struct EdgePointersAndUtf8 {
  void (*fn)(int);
  void (*fn_null)(int);
  volatile int* vol_ptr;
  volatile int* vol_null;
  int Inner::* mptr;
  std::u8string u8_str;
  std::u8string_view u8_sv;
  const char8_t* u8_cstr;
  const char8_t* u8_null;
  char8_t u8_arr_z[8];
  char8_t u8_arr_full[4];
  char16_t ch16;
  char32_t ch32;
};

struct Empty {};

struct Outer {
  Inner inner;
  int id;
};

struct NonReflectable {
  explicit NonReflectable(int v) : secret(v) {}
  int secret;
};

struct CustomFormatted {
  int a;
  int b;
};

struct BinaryBox {
  std::vector<std::byte> vec;
  std::array<std::byte, 4> arr;
  std::span<const std::byte> sp;
  std::string tagged;
  std::string empty_tagged;
};

class Account {
 public:
  Account() = default;
  Account(int id, std::string name, std::string secret)
      : id_(id), name_(std::move(name)), secret_(std::move(secret)) {}

 private:
  friend struct refl::meta_config<Account>;
  int id_{};
  std::string name_{};
  std::string secret_{};
};

class IntrusiveBox {
 public:
  explicit IntrusiveBox(int v) : value_(v) {}

 private:
  friend struct refl::reflect_access;
  static constexpr std::string_view refl_name() noexcept { return "Box"; }
  static constexpr auto refl_fields() noexcept {
    return std::make_tuple(refl::field<&IntrusiveBox::value_>(refl::alias<"val">));
  }
  int value_{};
};

struct Primitives {
  bool flag;
  char ch_plain;
  char ch_nl;
  char ch_ctrl;
  std::int8_t i8;
  std::uint8_t u8;
  std::int64_t i64_min;
  std::uint64_t u64_max;
  float f_val;
  double d_nan;
  double d_pos_inf;
  double d_neg_inf;
};

struct TextAndArrays {
  char fixed_z[8];
  char fixed_full[4];
  std::string s;
  std::string_view sv;
  const char* cstr;
  const char* cstr_null;
};

struct ContainersAndWrappers {
  Color mapped;
  Color unmapped;
  std::optional<int> opt_some;
  std::optional<int> opt_none;
  std::unique_ptr<int> uptr;
  std::shared_ptr<int> sptr_null;
  const int* raw_ptr;
  const int* raw_null;
  std::variant<int, std::string> var;
  std::pair<int, std::string> pr;
  std::tuple<int, bool, char> tup;
  std::vector<int> vec;
  std::set<int> st;
  std::array<int, 2> arr;
  std::span<const int> sp;
  int c_arr[3];
  std::map<std::string, int> mp;
};

struct Node {
  int val;
  std::optional<Inner> child;
};

}  // namespace string_test

template <>
struct refl::meta_config<string_test::Account> {
  static constexpr std::string_view name = "UserAccount";
  static constexpr auto fields = std::make_tuple(
      refl::field<&string_test::Account::id_>(refl::alias<"user_id">),
      refl::field<&string_test::Account::name_>(refl::alias<"name">),
      refl::field<&string_test::Account::secret_>(refl::skip));
};

template <>
struct refl::meta_config<string_test::BinaryBox> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&string_test::BinaryBox::vec>(),
      refl::field<&string_test::BinaryBox::arr>(),
      refl::field<&string_test::BinaryBox::sp>(),
      refl::field<&string_test::BinaryBox::tagged>(iguana::binary),
      refl::field<&string_test::BinaryBox::empty_tagged>(iguana::binary));
};

template <>
struct iguana::custom_codec<string_test::CustomFormatted, iguana::string::format> {
  [[nodiscard]] static iguana::expected<void, iguana::error> write(
      const string_test::CustomFormatted& v, iguana::codec::string_sink& sink,
      const iguana::string::write_options&) {
    sink.append("custom(");
    sink.append(std::to_string(v.a));
    sink.push_back(':');
    sink.append(std::to_string(v.b));
    sink.push_back(')');
    return {};
  }
};

TEST_CASE("basic struct, pointer overloads, and show_size options") {
  string_test::Inner in{"node", 7};
  const std::string expected_default =
      "Inner[size=" + std::to_string(sizeof(string_test::Inner)) +
      "](label=\"node\", count=7)";
  CHECK(iguana::to_string(in) == expected_default);

  // T* and const T* overloads
  string_test::Inner* mut_ptr = &in;
  const string_test::Inner* const_ptr = &in;
  CHECK(iguana::to_string(mut_ptr) == expected_default);
  CHECK(iguana::to_string(const_ptr) == expected_default);

  // nullptr pointer overloads
  string_test::Inner* null_mut = nullptr;
  const string_test::Inner* null_const = nullptr;
  CHECK(iguana::to_string(null_mut) == "nullptr");
  CHECK(iguana::to_string(null_const) == "nullptr");
  CHECK(iguana::to_string(nullptr) == "nullptr");

  // Appending to existing buffer
  std::string buf = "prefix:";
  iguana::to_string(const_ptr, buf);
  iguana::to_string(null_const, buf);
  CHECK(buf == "prefix:" + expected_default + "nullptr");

  // show_size = false
  CHECK(iguana::to_string(in, {.show_size = false}) ==
        "Inner(label=\"node\", count=7)");

  // Empty struct
  string_test::Empty empty{};
  CHECK(iguana::to_string(empty) ==
        "Empty[size=" + std::to_string(sizeof(string_test::Empty)) + "]()");
}

TEST_CASE("nested struct and show_nested_size") {
  string_test::Outer out{{"edge", 3}, 42};
  const std::string s_default = iguana::to_string(out);
  CHECK(s_default ==
        "Outer[size=" + std::to_string(sizeof(string_test::Outer)) +
            "](inner=Inner(label=\"edge\", count=3), id=42)");

  const std::string s_nested =
      iguana::to_string(out, {.show_nested_size = true});
  CHECK(s_nested ==
        "Outer[size=" + std::to_string(sizeof(string_test::Outer)) +
            "](inner=Inner[size=" + std::to_string(sizeof(string_test::Inner)) +
            "](label=\"edge\", count=3), id=42)");
}

TEST_CASE("primitives, special floats, and char escaping") {
  string_test::Primitives p{
      .flag = true,
      .ch_plain = 'A',
      .ch_nl = '\n',
      .ch_ctrl = '\x07',
      .i8 = -128,
      .u8 = 255,
      .i64_min = std::numeric_limits<std::int64_t>::min(),
      .u64_max = std::numeric_limits<std::uint64_t>::max(),
      .f_val = 1.5f,
      .d_nan = std::numeric_limits<double>::quiet_NaN(),
      .d_pos_inf = std::numeric_limits<double>::infinity(),
      .d_neg_inf = -std::numeric_limits<double>::infinity(),
  };

  const std::string out = iguana::to_string(p, {.show_size = false});
  CHECK(out.find("flag=true") != std::string::npos);
  CHECK(out.find("ch_plain='A'") != std::string::npos);
  CHECK(out.find("ch_nl='\\n'") != std::string::npos);
  CHECK(out.find("ch_ctrl='\\x07'") != std::string::npos);
  CHECK(out.find("i8=-128") != std::string::npos);
  CHECK(out.find("u8=255") != std::string::npos);
  CHECK(out.find("i64_min=-9223372036854775808") != std::string::npos);
  CHECK(out.find("u64_max=18446744073709551615") != std::string::npos);
  CHECK(out.find("f_val=1.5") != std::string::npos);
  CHECK(out.find("d_nan=nan") != std::string::npos);
  CHECK(out.find("d_pos_inf=inf") != std::string::npos);
  CHECK(out.find("d_neg_inf=-inf") != std::string::npos);
}

TEST_CASE("strings, fixed char arrays, escaping, and quote_strings") {
  string_test::TextAndArrays t{
      .fixed_z = {'o', 'k', '\0', 'x', 'y', 'z', 'a', 'b'},
      .fixed_full = {'a', 'b', 'c', 'd'},
      .s = std::string("a\"b\\c\nd\x01", 8) + std::string("\0z", 2),
      .sv = "hello",
      .cstr = "world",
      .cstr_null = nullptr,
  };

  const std::string quoted = iguana::to_string(t, {.show_size = false});
  CHECK(quoted ==
        "TextAndArrays(fixed_z=\"ok\", fixed_full=\"abcd\", "
        "s=\"a\\\"b\\\\c\\nd\\x01\\0z\", sv=\"hello\", "
        "cstr=\"world\", cstr_null=nullptr)");

  const std::string unquoted = iguana::to_string(
      t, {.show_size = false, .quote_strings = false, .escape_strings = false});
  CHECK(unquoted.find("fixed_z=ok") != std::string::npos);
  CHECK(unquoted.find("sv=hello") != std::string::npos);
  CHECK(unquoted.find("cstr=world") != std::string::npos);
}

TEST_CASE("enums, wrappers, containers, pointers, and truncation") {
  const int target = 123;
  const int span_data[3] = {10, 20, 30};
  string_test::ContainersAndWrappers cw{
      .mapped = string_test::Color::Green,
      .unmapped = static_cast<string_test::Color>(99),
      .opt_some = 7,
      .opt_none = std::nullopt,
      .uptr = std::make_unique<int>(55),
      .sptr_null = nullptr,
      .raw_ptr = &target,
      .raw_null = nullptr,
      .var = std::string("alt"),
      .pr = {1, "two"},
      .tup = {3, false, 'k'},
      .vec = {1, 2, 3, 4, 5},
      .st = {9, 4},
      .arr = {7, 8},
      .sp = std::span<const int>(span_data),
      .c_arr = {11, 22, 33},
      .mp = {{"a", 1}, {"b", 2}, {"c", 3}},
  };

  const std::string out = iguana::to_string(cw, {.show_size = false});
  CHECK(out.find("mapped=Green") != std::string::npos);
  CHECK(out.find("unmapped=Color(99)") != std::string::npos);
  CHECK(out.find("opt_some=7") != std::string::npos);
  CHECK(out.find("opt_none=null") != std::string::npos);
  CHECK(out.find("uptr=55") != std::string::npos);
  CHECK(out.find("sptr_null=null") != std::string::npos);
  CHECK(out.find("raw_ptr=0x") != std::string::npos);
  CHECK(out.find("raw_null=nullptr") != std::string::npos);
  CHECK(out.find("var=\"alt\"") != std::string::npos);
  CHECK(out.find("pr=(1, \"two\")") != std::string::npos);
  CHECK(out.find("tup=(3, false, 'k')") != std::string::npos);
  CHECK(out.find("vec=[1, 2, 3, 4, 5]") != std::string::npos);
  CHECK(out.find("st=[4, 9]") != std::string::npos);
  CHECK(out.find("arr=[7, 8]") != std::string::npos);
  CHECK(out.find("sp=[10, 20, 30]") != std::string::npos);
  CHECK(out.find("c_arr=[11, 22, 33]") != std::string::npos);
  CHECK(out.find("mp={\"a\": 1, \"b\": 2, \"c\": 3}") != std::string::npos);

  const std::string enum_int = iguana::to_string(
      cw, {.show_size = false, .write_enum_as_string = false});
  CHECK(enum_int.find("mapped=Color(1)") != std::string::npos);

  const std::string trunc =
      iguana::to_string(cw, {.show_size = false, .max_elements = 2});
  CHECK(trunc.find("vec=[1, 2, ... (+3 more)]") != std::string::npos);
  CHECK(trunc.find("c_arr=[11, 22, ... (+1 more)]") != std::string::npos);
  CHECK(trunc.find("mp={\"a\": 1, \"b\": 2, ... (+1 more)}") !=
        std::string::npos);
}

TEST_CASE("binary payloads and max_binary_bytes truncation") {
  const std::array<std::byte, 6> raw_span{
      std::byte{0x01}, std::byte{0x23}, std::byte{0x45},
      std::byte{0x67}, std::byte{0x89}, std::byte{0xab}};
  string_test::BinaryBox box{
      .vec = {std::byte{0xde}, std::byte{0xad}, std::byte{0xbe}, std::byte{0xef}},
      .arr = {std::byte{0x0a}, std::byte{0x0b}, std::byte{0x0c}, std::byte{0x0d}},
      .sp = std::span<const std::byte>(raw_span),
      .tagged = "\x12\x34\x56\x78",
      .empty_tagged = "",
  };

  const std::string out = iguana::to_string(box, {.show_size = false});
  CHECK(out.find("vec=<bin:4 bytes deadbeef>") != std::string::npos);
  CHECK(out.find("arr=<bin:4 bytes 0a0b0c0d>") != std::string::npos);
  CHECK(out.find("sp=<bin:6 bytes 0123456789ab>") != std::string::npos);
  CHECK(out.find("tagged=<bin:4 bytes 12345678>") != std::string::npos);
  CHECK(out.find("empty_tagged=<bin:0 bytes>") != std::string::npos);

  const std::string trunc = iguana::to_string(
      box, {.show_size = false, .max_binary_bytes = 2});
  CHECK(trunc.find("vec=<bin:4 bytes dead...>") != std::string::npos);
  CHECK(trunc.find("sp=<bin:6 bytes 0123...>") != std::string::npos);
  CHECK(trunc.find("tagged=<bin:4 bytes 1234...>") != std::string::npos);
}

TEST_CASE("meta_config, reflect_access, pretty, serialize, custom_codec, fallback") {
  string_test::Account acc{1001, "alice", "top-secret"};
  const std::string acc_str = iguana::to_string(&acc, {.show_size = false});
  CHECK(acc_str == "UserAccount(user_id=1001, name=\"alice\")");
  CHECK(acc_str.find("top-secret") == std::string::npos);

  string_test::IntrusiveBox ibox{77};
  CHECK(iguana::to_string(ibox, {.show_size = false}) == "Box(val=77)");

  string_test::Outer pretty_obj{{"edge", 3}, 42};
  const std::string pretty = iguana::to_string(
      pretty_obj, {.show_size = false, .pretty = true, .indent = 2});
  CHECK(pretty ==
        "Outer(\n"
        "  inner=Inner(\n"
        "    label=\"edge\",\n"
        "    count=3\n"
        "  ),\n"
        "  id=42\n"
        ")");

  auto ser = iguana::serialize<iguana::string::format>(
      pretty_obj, {.show_size = false});
  CHECK(ser.has_value());
  CHECK(*ser == "Outer(inner=Inner(label=\"edge\", count=3), id=42)");

  string_test::CustomFormatted cf{3, 4};
  CHECK(iguana::to_string(cf) == "custom(3:4)");

  string_test::NonReflectable nr{9};
  const std::string nr_str = iguana::to_string(nr);
  CHECK(nr_str == "<NonReflectable>");

  // max_depth protection
  string_test::Node deep{1, string_test::Inner{"leaf", 2}};
  const std::string shallow =
      iguana::to_string(deep, {.show_size = false, .max_depth = 1});
  CHECK(shallow == "Node(val=1, child=Inner(label=<max_depth>, count=<max_depth>))");
}

TEST_CASE("unscoped (legacy C-style) enums") {
  CHECK(iguana::to_string(string_test::ModeSafe) == "ModeSafe");
  CHECK(iguana::to_string(string_test::CodeErr) == "CodeErr");

  string_test::LegacyEnumHolder h{
      .mode = string_test::ModeFast,
      .unmapped_mode = static_cast<string_test::LegacyMode>(3),
      .code = string_test::CodeErr,
      .unmapped_code = static_cast<string_test::LegacyCode>(99),
  };

  CHECK(iguana::to_string(h, {.show_size = false}) ==
        "LegacyEnumHolder(mode=ModeFast, unmapped_mode=LegacyMode(3), "
        "code=CodeErr, unmapped_code=LegacyCode(99))");

  CHECK(iguana::to_string(
            h, {.show_size = false, .write_enum_as_string = false}) ==
        "LegacyEnumHolder(mode=LegacyMode(1), unmapped_mode=LegacyMode(3), "
        "code=LegacyCode(-1), unmapped_code=LegacyCode(99))");
}

TEST_CASE("function pointers, volatile pointers, member pointers, and UTF-8 / wide chars") {
  volatile int vol_val = 42;
  string_test::EdgePointersAndUtf8 ep{
      .fn = string_test::sample_fn,
      .fn_null = nullptr,
      .vol_ptr = &vol_val,
      .vol_null = nullptr,
      .mptr = &string_test::Inner::count,
      .u8_str = u8"hello",
      .u8_sv = u8"world",
      .u8_cstr = u8"utf8",
      .u8_null = nullptr,
      .u8_arr_z = {u8'o', u8'k', u8'\0', u8'x', u8'y', u8'z', u8'a', u8'b'},
      .u8_arr_full = {u8'a', u8'b', u8'c', u8'd'},
      .ch16 = u'A',
      .ch32 = U'A',
  };

  const std::string out = iguana::to_string(ep, {.show_size = false});
  CHECK(out.find("fn=<") != std::string::npos);
  CHECK(out.find("fn_null=nullptr") != std::string::npos);
  CHECK(out.find("vol_ptr=0x") != std::string::npos);
  CHECK(out.find("vol_null=nullptr") != std::string::npos);
  CHECK(out.find("mptr=<") != std::string::npos);
  CHECK(out.find("u8_str=\"hello\"") != std::string::npos);
  CHECK(out.find("u8_sv=\"world\"") != std::string::npos);
  CHECK(out.find("u8_cstr=\"utf8\"") != std::string::npos);
  CHECK(out.find("u8_null=nullptr") != std::string::npos);
  CHECK(out.find("u8_arr_z=\"ok\"") != std::string::npos);
  CHECK(out.find("u8_arr_full=\"abcd\"") != std::string::npos);
  CHECK(out.find("ch16=65") != std::string::npos);
  CHECK(out.find("ch32=65") != std::string::npos);
}

TEST_CASE("string vector<bool> formatting") {
  const std::vector<bool> flags{true, false, true};
  CHECK(iguana::to_string(flags) == "[true, false, true]");
}
