#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <array>
#include <cmath>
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
#include <variant>
#include <vector>
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
#include <stdexcept>
#endif

#include "iguana/toml.hpp"

namespace toml_test {

enum class log_level { debug = 0, info = 1, warn = 2, error = 3 };

struct endpoint {
  std::string host;
  uint16_t port;
  bool tls;
  bool operator==(const endpoint&) const = default;
};

struct empty_table {
  bool operator==(const empty_table&) const = default;
};

struct server_config {
  std::string name;
  char tag_char;
  uint64_t max_bytes;
  double whole_float;
  log_level level;
  std::vector<bool> flags;
  std::vector<std::vector<int>> matrix;
  std::set<int> ports;
  std::array<int, 3> weights;
  std::pair<std::string, int> kv_pair;
  std::tuple<int, std::string, bool> meta;
  std::map<std::string, std::vector<std::string>> routes;
  std::optional<std::string> description;
  std::optional<int> omitted_opt;
  std::optional<empty_table> engaged_empty;
  std::unique_ptr<endpoint> backup;
  std::shared_ptr<endpoint> null_shared;
  std::variant<int, double, std::string> dyn_num;
  std::variant<std::monostate, endpoint> opt_var;
  endpoint primary;
  std::vector<endpoint> replicas;
};

struct time_record {
  iguana::toml::date d;
  iguana::toml::time t;
  iguana::toml::local_datetime ldt;
  iguana::toml::offset_datetime odt_utc;
  iguana::toml::offset_datetime odt_tz;
  bool operator==(const time_record&) const = default;
};

struct tricky_strings {
  std::string empty;
  std::string quotes;
  std::string multiline;
  std::string backslash;
  std::string ctrl_tab;
  std::string unicode;
  bool operator==(const tricky_strings&) const = default;
};

class auth_policy {
 public:
  auth_policy() = default;
  auth_policy(std::string issuer, int ttl_sec, int internal_ver)
      : issuer_(std::move(issuer)),
        ttl_sec_(ttl_sec),
        internal_ver_(internal_ver) {}

  std::string issuer_{};
  int ttl_sec_{};
  int internal_ver_{7};
};

struct duration_ms {
  int64_t ms{};
  bool operator==(const duration_ms&) const = default;
};

struct custom_holder {
  std::string label;
  duration_ms timeout;
  bool operator==(const custom_holder&) const = default;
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

}  // namespace toml_test

template <>
struct refl::meta_config<toml_test::auth_policy> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&toml_test::auth_policy::issuer_>(
          refl::alias<"issuer">, refl::required),
      refl::field<&toml_test::auth_policy::ttl_sec_>(
          refl::alias<"ttl.seconds">, refl::required),
      refl::field<&toml_test::auth_policy::internal_ver_>(refl::skip));
};

template <>
struct iguana::custom_codec<toml_test::duration_ms, iguana::toml::format> {
  static iguana::expected<void, iguana::error> write(
      const toml_test::duration_ms& v, iguana::codec::string_sink& sink,
      const iguana::toml::write_options&) {
    sink.push_back('"');
    char buf[32];
    auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), v.ms);
    (void)ec;
    sink.append(buf, static_cast<size_t>(ptr - buf));
    sink.append("ms\"", 3);
    return {};
  }

  static iguana::expected<void, iguana::error> read(
      toml_test::duration_ms& v, iguana::codec::text_cursor& cur,
      const iguana::toml::read_options&) {
    if (!cur.consume('"')) {
      return cur.make_err(iguana::errc::expected_quote, "expected '\"'");
    }
    const char* start = cur.cur();
    while (!cur.eof() && cur.peek() >= '0' && cur.peek() <= '9') {
      cur.advance();
    }
    if (cur.cur() == start) {
      return cur.make_err(iguana::errc::invalid_number, "expected digits");
    }
    int64_t val = 0;
    auto [ptr, ec] = std::from_chars(start, cur.cur(), val);
    if (ec != std::errc{} || ptr != cur.cur()) {
      return cur.make_err(iguana::errc::number_out_of_range, "overflow");
    }
    if (!cur.consume("ms\"")) {
      return cur.make_err(iguana::errc::invalid_argument, "expected ms\"");
    }
    v.ms = val;
    return {};
  }
};

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
template <>
struct refl::meta_config<toml_test::valueless_box> {
  static constexpr auto fields =
      std::make_tuple(refl::field<&toml_test::valueless_box::x>());
};
#endif

using namespace iguana;

TEST_CASE("toml full nested struct, tables, aot, containers, and variants") {
  toml_test::server_config src{
      "gateway",
      'G',
      18446744073709551000ULL,
      42.0,
      toml_test::log_level::warn,
      {true, false, true},
      {{1, 2}, {3, 4, 5}},
      {80, 443, 8443},
      {10, 20, 30},
      {"env", 7},
      {9, "prod", true},
      {{"api", {"/v1", "/v2"}}, {"health", {"/ping"}}},
      std::string("main gateway"),
      std::nullopt,
      toml_test::empty_table{},
      std::make_unique<toml_test::endpoint>(
          toml_test::endpoint{"backup.local", 9000, false}),
      nullptr,
      2.0,
      toml_test::endpoint{"optvar.local", 7070, true},
      {"127.0.0.1", 8080, true},
      {{"10.0.0.1", 8081, false}, {"10.0.0.2", 8082, true}}};

  auto doc = to_toml(src);
  REQUIRE(doc.has_value());
  CHECK(doc->find("[primary]") != std::string::npos);
  CHECK(doc->find("[[replicas]]") != std::string::npos);
  CHECK(doc->find("whole_float = 42.0") != std::string::npos);
  CHECK(doc->find("omitted_opt") == std::string::npos);
  CHECK(doc->find("null_shared") == std::string::npos);

  auto dst = from_toml<toml_test::server_config>(*doc);
  REQUIRE(dst.has_value());
  CHECK(dst->name == src.name);
  CHECK(dst->tag_char == src.tag_char);
  CHECK(dst->max_bytes == src.max_bytes);
  CHECK(dst->whole_float == src.whole_float);
  CHECK(dst->level == src.level);
  CHECK(dst->flags == src.flags);
  CHECK(dst->matrix == src.matrix);
  CHECK(dst->ports == src.ports);
  CHECK(dst->weights == src.weights);
  CHECK(dst->kv_pair == src.kv_pair);
  CHECK(dst->meta == src.meta);
  CHECK(dst->routes == src.routes);
  CHECK(dst->description == src.description);
  CHECK(!dst->omitted_opt.has_value());
  CHECK(dst->engaged_empty.has_value());
  REQUIRE(dst->backup != nullptr);
  CHECK(*dst->backup == *src.backup);
  CHECK(dst->null_shared == nullptr);
  REQUIRE(std::holds_alternative<double>(dst->dyn_num));
  CHECK(std::get<double>(dst->dyn_num) == 2.0);
  REQUIRE(std::holds_alternative<toml_test::endpoint>(dst->opt_var));
  CHECK(std::get<toml_test::endpoint>(dst->opt_var) ==
        std::get<toml_test::endpoint>(src.opt_var));
  CHECK(dst->primary == src.primary);
  CHECK(dst->replicas == src.replicas);

  // Also test prefer_inline_tables + blank_line_between_tables = false
  auto inline_doc =
      serialize<toml::format>(src, {.prefer_inline_tables = true,
                                    .write_enum_as_string = false,
                                    .blank_line_between_tables = false});
  REQUIRE(inline_doc.has_value());
  CHECK(inline_doc->find("[primary]") == std::string::npos);
  CHECK(inline_doc->find("[[replicas]]") == std::string::npos);
  CHECK(inline_doc->find("level = 2") != std::string::npos);
  auto inline_dst = deserialize<toml::format, toml_test::server_config>(*inline_doc);
  REQUIRE(inline_dst.has_value());
  CHECK(inline_dst->primary == src.primary);
  CHECK(inline_dst->replicas == src.replicas);
  CHECK(inline_dst->level == src.level);
}

TEST_CASE("toml RFC 3339 date and time types roundtrip and validation") {
  toml_test::time_record src{
      {2024, 2, 29},
      {7, 32, 0, 123000000},
      {{1979, 5, 27}, {7, 32, 0, 500}},
      {{1979, 5, 27}, {7, 32, 0, 0}, 0},
      {{2026, 12, 6}, {9, 15, 30, 999999999}, 480}};

  auto doc = to_toml(src);
  REQUIRE(doc.has_value());
  CHECK(doc->find("d = 2024-02-29") != std::string::npos);
  CHECK(doc->find("t = 07:32:00.123\n") != std::string::npos);
  CHECK(doc->find("ldt = 1979-05-27T07:32:00.0000005\n") != std::string::npos);
  CHECK(doc->find("odt_utc = 1979-05-27T07:32:00Z\n") != std::string::npos);
  CHECK(doc->find("odt_tz = 2026-12-06T09:15:30.999999999+08:00\n") !=
        std::string::npos);

  auto dst = from_toml<toml_test::time_record>(*doc);
  REQUIRE(dst.has_value());
  CHECK(*dst == src);

  // Space separator, lowercase t/z, negative offset, fractional truncation
  struct loose_dt {
    toml::local_datetime a;
    toml::offset_datetime b;
    toml::time c;
  };
  std::string_view input =
      "a = 2020-01-15 08:09:10\n"
      "b = 2020-01-15t08:09:10.123456789999-07:30\n"
      "c = 23:59:60\n";
  auto parsed = from_toml<loose_dt>(input);
  REQUIRE(parsed.has_value());
  CHECK(parsed->a == toml::local_datetime{{2020, 1, 15}, {8, 9, 10, 0}});
  CHECK(parsed->b == toml::offset_datetime{{2020, 1, 15}, {8, 9, 10, 123456789}, -450});
  CHECK(parsed->c == toml::time{23, 59, 60, 0});

  // Invalid leap year / out of range rejected
  struct single_dt {
    toml::date d;
  };
  CHECK(from_toml<single_dt>("d = 2023-02-29\n").error().code ==
        errc::invalid_datetime);
  CHECK(from_toml<single_dt>("d = 2024-13-01\n").error().code ==
        errc::invalid_datetime);
  struct single_odt {
    toml::offset_datetime dt;
  };
  CHECK(from_toml<single_odt>("dt = 2024-01-01T25:00:00Z\n").error().code ==
        errc::invalid_datetime);
  CHECK(from_toml<single_odt>("dt = 2024-01-01T12:00:00+24:00\n").error().code ==
        errc::invalid_datetime);

  // Invalid date write fails cleanly and rolls back output
  std::string out = "prefix";
  auto bad_write = to_toml(single_dt{{2023, 2, 29}}, out);
  REQUIRE(!bad_write.has_value());
  CHECK(bad_write.error().code == errc::invalid_datetime);
  CHECK(out == "prefix");
}

TEST_CASE("toml strings, multiline, escapes, numbers, and special floats") {
  toml_test::tricky_strings src{"",
                                "say \"hi\" and 'ok'",
                                "line1\nline2\r\nline3",
                                "C:\\path\\to\\file",
                                "a\tb\bc\f",
                                "\xE4\xB8\xAD\xE6\x96\x87\xF0\x9F\x98\x80"};

  auto escaped = to_toml(src, {.escape_unicode = true});
  REQUIRE(escaped.has_value());
  CHECK(escaped->find("\\U0001f600") != std::string::npos);
  auto dst = from_toml<toml_test::tricky_strings>(*escaped);
  REQUIRE(dst.has_value());
  CHECK(*dst == src);

  // Multiline basic (line-ending backslash, 5 closing quotes), multiline literal, hex/oct/bin, inf/nan
  struct syntax_mix {
    std::string ml_basic;
    std::string ml_lit;
    int64_t dec_us;
    int64_t int_min;
    uint64_t hex_u;
    uint64_t oct_u;
    uint64_t bin_u;
    double pinf;
    double ninf;
    double nanv;
  };
  std::string_view input =
      "\xEF\xBB\xBF"
      "ml_basic = \"\"\"\r\n"
      "The quick brown \\\r\n"
      "   \t fox \"\"\"\"\"\"  # wait: 5 quotes below\n"
      "ml_lit = '''\n"
      "C:\\raw\\path''\n"
      "end'''''\n"
      "dec_us = +1_000_000\n"
      "int_min = -9223372036854775808\n"
      "hex_u = 0xdead_beef\n"
      "oct_u = 0o755\n"
      "bin_u = 0b1101_0010\n"
      "pinf = +inf\n"
      "ninf = -inf\n"
      "nanv = nan\n";
  // Fix line above: 5 closing quotes inside multiline basic string test cleanly
  std::string valid_input(input);
  auto pos6 = valid_input.find("\"\"\"\"\"\"");
  valid_input.replace(pos6, 6, "end\"\"\"\"\"");

  auto mx = from_toml<syntax_mix>(valid_input);
  REQUIRE(mx.has_value());
  CHECK(mx->ml_basic == "The quick brown fox end\"\"");
  CHECK(mx->ml_lit == "C:\\raw\\path''\nend''");
  CHECK(mx->dec_us == 1000000);
  CHECK(mx->int_min == std::numeric_limits<int64_t>::min());
  CHECK(mx->hex_u == 0xdeadbeefULL);
  CHECK(mx->oct_u == 0755ULL);
  CHECK(mx->bin_u == 0b11010010ULL);
  CHECK(std::isinf(mx->pinf));
  CHECK(mx->pinf > 0);
  CHECK(std::isinf(mx->ninf));
  CHECK(mx->ninf < 0);
  CHECK(std::isnan(mx->nanv));
}

TEST_CASE("toml dotted keys, super-tables, aot subtables, meta_config, span, string_view, custom_codec") {
  // Super-table defined AFTER subtable, dotted keys, AOT with nested subtable
  struct nested_sub {
    int k;
  };
  struct item {
    std::string id;
    nested_sub meta;
  };
  struct root_doc {
    std::string title;
    toml_test::endpoint ep;
    std::vector<item> items;
  };
  std::string_view super_input = R"toml(
    [ep]
    host = "localhost"
    port = 8080
    tls = false

    [[items]]
    id = "i1"
    [items.meta]
    k = 11

    [[items]]
    id = "i2"
    [items.meta]
    k = 22
  )toml";
  auto r1 = from_toml<root_doc>(super_input);
  REQUIRE(r1.has_value());
  CHECK(r1->ep == toml_test::endpoint{"localhost", 8080, false});
  REQUIRE(r1->items.size() == 2);
  CHECK(r1->items[0].id == "i1");
  CHECK(r1->items[0].meta.k == 11);
  CHECK(r1->items[1].id == "i2");
  CHECK(r1->items[1].meta.k == 22);

  // Explicit super-table after subtable
  struct super_sub {
    int val;
  };
  struct super_parent {
    std::string name;
    super_sub sub;
  };
  struct super_root {
    super_parent parent;
  };
  std::string_view super_order =
      "[parent.sub]\nval = 99\n\n[parent]\nname = \"ok\"\n";
  auto sr = from_toml<super_root>(super_order);
  REQUIRE(sr.has_value());
  CHECK(sr->parent.name == "ok");
  CHECK(sr->parent.sub.val == 99);

  // meta_config (alias with dot, required, skip) & allow_unknown_fields = false
  toml_test::auth_policy ap{"https://auth.local", 3600, 99};
  auto ap_toml = to_toml(ap);
  REQUIRE(ap_toml.has_value());
  CHECK(ap_toml->find("\"ttl.seconds\" = 3600") != std::string::npos);
  CHECK(ap_toml->find("internal_ver") == std::string::npos);
  auto ap_back = from_toml<toml_test::auth_policy>(*ap_toml);
  REQUIRE(ap_back.has_value());
  CHECK(ap_back->issuer_ == "https://auth.local");
  CHECK(ap_back->ttl_sec_ == 3600);
  CHECK(ap_back->internal_ver_ == 7);

  auto ap_missing = from_toml<toml_test::auth_policy>("issuer = \"only\"\n");
  REQUIRE(!ap_missing.has_value());
  CHECK(ap_missing.error().code == errc::missing_required_field);
  CHECK(ap_missing.error().message == "ttl.seconds");

  auto ap_unknown = from_toml<toml_test::auth_policy>(
      "issuer = \"a\"\n\"ttl.seconds\" = 1\nextra = 2\n",
      {.allow_unknown_fields = false});
  REQUIRE(!ap_unknown.has_value());
  CHECK(ap_unknown.error().code == errc::unknown_field);

  // std::string_view zero-copy & escaped rejection
  struct sv_box {
    std::string_view raw;
    std::map<std::string_view, int> mp;
  };
  std::string_view sv_in = "raw = 'plain'\n[mp]\n\"k\" = 1\n";
  sv_box svb{};
  REQUIRE(from_toml(svb, sv_in).has_value());
  CHECK(svb.raw == "plain");
  CHECK(svb.mp["k"] == 1);

  sv_box svb_esc{};
  CHECK(from_toml(svb_esc, "raw = \"a\\nb\"\n").error().code ==
        errc::invalid_escape);
  CHECK(from_toml(svb_esc, "raw = 'ok'\n[mp]\n\"a\\nb\" = 1\n").error().code ==
        errc::invalid_escape);

  // std::span deserialization + const span rejection
  int buf[3]{};
  struct span_box {
    std::span<int> s;
  };
  span_box sp{std::span<int>(buf, 3)};
  REQUIRE(from_toml(sp, "s = [4, 5, 6]\n").has_value());
  CHECK(buf[0] == 4);
  CHECK(buf[1] == 5);
  CHECK(buf[2] == 6);
  CHECK(from_toml(sp, "s = [4, 5]\n").error().code == errc::type_mismatch);

  struct const_span_box {
    std::span<const int> cs;
  };
  const_span_box csp{};
  CHECK(from_toml(csp, "cs = [1]\n").error().code == errc::unsupported_type);

  // custom_codec member & root
  toml_test::custom_holder ch{"api", {250}};
  auto ch_doc = to_toml(ch);
  REQUIRE(ch_doc.has_value());
  CHECK(ch_doc->find("timeout = \"250ms\"") != std::string::npos);
  auto ch_back = from_toml<toml_test::custom_holder>(*ch_doc);
  REQUIRE(ch_back.has_value());
  CHECK(*ch_back == ch);

  toml_test::duration_ms root_dur{777};
  auto rd_doc = to_toml(root_dur);
  REQUIRE(rd_doc.has_value());
  CHECK(*rd_doc == "\"777ms\"");
  auto rd_back = from_toml<toml_test::duration_ms>(*rd_doc);
  REQUIRE(rd_back.has_value());
  CHECK(*rd_back == root_dur);
}

TEST_CASE("toml strict v1.0 errors, null-in-array rollback, depth, and line:col diagnostics") {
  using m_t = std::map<std::string, int>;
  struct nested_map {
    std::map<std::string, m_t> m;
  };
  struct nested_list {
    std::vector<m_t> items;
  };

  // Duplicate key
  CHECK(from_toml<m_t>("a = 1\na = 2\n").error().code == errc::duplicate_key);

  // Table redefinition & inline table immutability & dotted-key vs header conflict
  CHECK(from_toml<nested_map>("[a]\nx = 1\n[a]\ny = 2\n").error().code ==
        errc::table_redefinition);
  CHECK(from_toml<nested_map>("a = { x = 1 }\n[a]\ny = 2\n").error().code ==
        errc::table_redefinition);
  CHECK(from_toml<nested_map>("a = { x = 1 }\na.y = 2\n").error().code ==
        errc::table_redefinition);
  CHECK(from_toml<nested_map>("a.x = 1\n[a]\ny = 2\n").error().code ==
        errc::table_redefinition);
  CHECK(from_toml<nested_map>("[a.b]\nx = 1\n[a]\nb.y = 2\n").error().code ==
        errc::table_redefinition);
  CHECK(from_toml<nested_list>("items = [{ x = 1 }]\n[[items]]\nx = 2\n")
            .error()
            .code == errc::table_redefinition);

  // Inline table newline & trailing comma forbidden in TOML v1.0
  CHECK(from_toml<nested_map>("a = {\nx = 1\n}\n").error().code ==
        errc::expected_object_close);
  CHECK(from_toml<nested_map>("a = { x = 1, }\n").error().code ==
        errc::invalid_key);

  // Number & string & UTF-8 errors
  CHECK(from_toml<m_t>("a = 01\n").error().code == errc::invalid_number);
  CHECK(from_toml<m_t>("a = 1__2\n").error().code == errc::invalid_number);
  CHECK(from_toml<m_t>("a = 1.\n").error().code == errc::invalid_number);
  CHECK(from_toml<m_t>("a = +0x1\n").error().code == errc::invalid_number);
  struct s_box {
    std::string s;
  };
  CHECK(from_toml<s_box>("s = \"\\uD800\"\n").error().code ==
        errc::invalid_unicode_escape);
  CHECK(from_toml<s_box>("s = \"\"\"\"\"\"\"\"\"\"\"\"\n").error().code ==
        errc::unterminated_quote);
  CHECK(from_toml<s_box>("s = \"\xFF\xFE\"\n").error().code ==
        errc::invalid_utf8);
  CHECK(from_toml<m_t>("[bad\n").error().code == errc::invalid_table_header);
  CHECK(from_toml<m_t>("a 1\n").error().code == errc::expected_equals);

  // Max depth exceeded (must not be swallowed inside std::variant)
  struct var_box {
    std::variant<int, std::vector<std::vector<int>>> v;
  };
  auto depth_err =
      from_toml<var_box>("v = [[[1]]]\n", {.max_depth = 3});
  REQUIRE(!depth_err.has_value());
  CHECK(depth_err.error().code == errc::max_depth_exceeded);

  // Empty optional inside array rejected with buffer rollback
  struct opt_arr {
    std::vector<std::optional<int>> xs;
  };
  std::string out = "keep";
  auto null_arr_err = to_toml(opt_arr{{1, std::nullopt}}, out);
  REQUIRE(!null_arr_err.has_value());
  CHECK(null_arr_err.error().code == errc::unsupported_type);
  CHECK(out == "keep");

  // Line/col describe
  std::string_view bad = "a = 1\nb = 01\n";
  auto bad_res = from_toml<m_t>(bad);
  REQUIRE(!bad_res.has_value());
  auto desc = bad_res.error().describe(bad);
  CHECK(desc.find("[invalid_number]") != std::string::npos);
  CHECK(desc.find("line 2, col 5") != std::string::npos);
}

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
TEST_CASE("toml valueless variant returns invalid_argument cleanly") {
  std::variant<int, toml_test::valueless_box> valueless(1);
  try {
    valueless.emplace<1>(-1);
  }
  catch (const std::runtime_error&) {
  }
  REQUIRE(valueless.valueless_by_exception());

  struct holder {
    std::variant<int, toml_test::valueless_box> v;
  };
  holder h{valueless};
  std::string out = "prefix";
  auto r_field = to_toml(h, out);
  REQUIRE(!r_field.has_value());
  CHECK(r_field.error().code == errc::invalid_argument);
  CHECK(out == "prefix");

  std::vector<std::variant<int, toml_test::valueless_box>> seq{valueless};
  struct seq_holder {
    std::vector<std::variant<int, toml_test::valueless_box>> seq;
  };
  auto r_seq = to_toml(seq_holder{seq});
  REQUIRE(!r_seq.has_value());
  CHECK(r_seq.error().code == errc::invalid_argument);
}
#endif
