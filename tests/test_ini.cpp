#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <array>
#include <cmath>
#include <cstdint>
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

#include "iguana/ini.hpp"

namespace ini_test {

enum class log_level { debug = 0, info = 1, warn = 2, error = 3 };

struct endpoint {
  std::string host;
  uint16_t port;
  bool tls;
  bool operator==(const endpoint&) const = default;
};

struct deep_tls {
  bool verify_peer;
  std::string ca_path;
  bool operator==(const deep_tls&) const = default;
};

struct nested_http {
  uint16_t listen_port;
  deep_tls tls;
  bool operator==(const nested_http&) const = default;
};

struct server_config {
  std::string name;
  char mode_char;
  uint64_t max_conn;
  double threshold;
  log_level level;
  std::vector<bool> flags;
  std::vector<std::string> tags;
  std::set<int> ports;
  std::array<int, 3> weights;
  std::pair<std::string, int> kv_pair;
  std::tuple<int, std::string, bool> meta;
  std::optional<std::string> opt_set;
  std::optional<std::string> opt_empty_str;
  std::optional<std::string> opt_none;
  std::unique_ptr<endpoint> backup;
  std::variant<int, double, std::string> dyn_val;
  nested_http http;
  std::vector<endpoint> replicas;
};

struct tricky_strings {
  std::string empty;
  std::string lead_trail_ws;
  std::string semicolon_hash;
  std::string multiline;
  std::string quotes_bs;
  std::string comma_str;
  std::vector<std::string> list_with_commas;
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
  int internal_ver_{9};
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

}  // namespace ini_test

template <>
struct refl::meta_config<ini_test::auth_policy> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&ini_test::auth_policy::issuer_>(
          refl::alias<"issuer">, refl::required),
      refl::field<&ini_test::auth_policy::ttl_sec_>(
          refl::alias<"ttl_seconds">, refl::required),
      refl::field<&ini_test::auth_policy::internal_ver_>(refl::skip));
};

template <>
struct iguana::custom_codec<ini_test::duration_ms, iguana::ini::format> {
  static iguana::expected<void, iguana::error> write(
      const ini_test::duration_ms& v, iguana::codec::string_sink& sink,
      const iguana::ini::write_options&) {
    char buf[32];
    auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), v.ms);
    (void)ec;
    sink.append(buf, static_cast<size_t>(ptr - buf));
    sink.append("ms", 2);
    return {};
  }

  static iguana::expected<void, iguana::error> read(
      ini_test::duration_ms& v, iguana::codec::text_cursor& cur,
      const iguana::ini::read_options&) {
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
    if (!cur.consume("ms")) {
      return cur.make_err(iguana::errc::invalid_argument, "expected ms");
    }
    v.ms = val;
    return {};
  }
};

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
template <>
struct refl::meta_config<ini_test::valueless_box> {
  static constexpr auto fields =
      std::make_tuple(refl::field<&ini_test::valueless_box::x>());
};
#endif

using namespace iguana;

TEST_CASE("ini global keys, nested sections, indexed struct arrays (>=10), and containers") {
  std::vector<ini_test::endpoint> reps;
  for (int i = 0; i < 11; ++i) {
    reps.push_back(
        {"node-" + std::to_string(i), static_cast<uint16_t>(8000 + i),
         (i % 2 == 0)});
  }

  ini_test::server_config src{
      "gateway",
      'G',
      50000ULL,
      0.85,
      ini_test::log_level::warn,
      {true, false, true},
      {"prod", "cn-east"},
      {80, 443},
      {10, 20, 30},
      {"env", 7},
      {9, "ok", false},
      std::string("note"),
      std::string(""),
      std::nullopt,
      std::make_unique<ini_test::endpoint>(
          ini_test::endpoint{"backup.local", 9000, false}),
      3.5,
      {8443, {true, "/etc/ssl/ca.pem"}},
      std::move(reps)};

  auto ini_doc = to_ini(src);
  REQUIRE(ini_doc.has_value());
  CHECK(ini_doc->find("[http]") != std::string::npos);
  CHECK(ini_doc->find("[http.tls]") != std::string::npos);
  CHECK(ini_doc->find("[replicas.0]") != std::string::npos);
  CHECK(ini_doc->find("[replicas.10]") != std::string::npos);
  CHECK(ini_doc->find("opt_empty_str = \"\"") != std::string::npos);
  CHECK(ini_doc->find("opt_none") == std::string::npos);

  auto dst = from_ini<ini_test::server_config>(*ini_doc);
  REQUIRE(dst.has_value());
  CHECK(dst->name == src.name);
  CHECK(dst->mode_char == src.mode_char);
  CHECK(dst->max_conn == src.max_conn);
  CHECK(dst->threshold == doctest::Approx(src.threshold));
  CHECK(dst->level == src.level);
  CHECK(dst->flags == src.flags);
  CHECK(dst->tags == src.tags);
  CHECK(dst->ports == src.ports);
  CHECK(dst->weights == src.weights);
  CHECK(dst->kv_pair == src.kv_pair);
  CHECK(dst->meta == src.meta);
  CHECK(dst->opt_set == std::optional<std::string>("note"));
  REQUIRE(dst->opt_empty_str.has_value());
  CHECK(*dst->opt_empty_str == "");
  CHECK(!dst->opt_none.has_value());
  REQUIRE(dst->backup != nullptr);
  CHECK(*dst->backup == *src.backup);
  REQUIRE(std::holds_alternative<double>(dst->dyn_val));
  CHECK(std::get<double>(dst->dyn_val) == doctest::Approx(3.5));
  CHECK(dst->http == src.http);
  REQUIRE(dst->replicas.size() == 11);
  CHECK(dst->replicas == src.replicas);

  // Classic 2D map<string, map<string, string>>
  std::map<std::string, std::map<std::string, std::string>> cfg_map{
      {"core", {{"editor", "vim"}, {"autocrlf", "false"}}},
      {"user", {{"name", "Alice"}, {"email", "alice@example.com"}}}};
  auto map_doc = serialize<ini::format>(cfg_map);
  REQUIRE(map_doc.has_value());
  auto map_back =
      deserialize<ini::format,
                  std::map<std::string, std::map<std::string, std::string>>>(
          *map_doc);
  REQUIRE(map_back.has_value());
  CHECK(*map_back == cfg_map);
}

TEST_CASE("ini smart quoting, empty optional vs empty string, and array modes") {
  ini_test::tricky_strings src{
      "",
      "  padded  ",
      "a;b # not a comment",
      "line1\nline2\tindent",
      "\"q\" and \\slash",
      "single,with,commas",
      {"plain", "with, comma", "and #hash", ""}};

  auto doc = to_ini(src);
  REQUIRE(doc.has_value());
  auto dst = from_ini<ini_test::tricky_strings>(*doc);
  REQUIRE(dst.has_value());
  CHECK(*dst == src);

  // Repeated keys array mode + empty sequence + single comma-containing string
  struct list_holder {
    std::vector<std::string> items;
    std::vector<int> empty_nums;
    std::vector<std::string> one_comma;
  };
  list_holder lh{{"alpha", "beta, two", "gamma"}, {}, {"only,one"}};
  auto rep_doc = to_ini(lh, {.write_array_as_repeated_keys = true});
  REQUIRE(rep_doc.has_value());
  CHECK(rep_doc->find("items = alpha\n") != std::string::npos);
  auto rep_back = from_ini<list_holder>(*rep_doc);
  REQUIRE(rep_back.has_value());
  CHECK(rep_back->items == lh.items);
  CHECK(rep_back->empty_nums.empty());
  CHECK(rep_back->one_comma == lh.one_comma);

  // Single-element list containing comma in default comma mode
  auto comma_doc = to_ini(lh);
  REQUIRE(comma_doc.has_value());
  auto comma_back = from_ini<list_holder>(*comma_doc);
  REQUIRE(comma_back.has_value());
  CHECK(comma_back->items == lh.items);
  CHECK(comma_back->empty_nums.empty());
  CHECK(comma_back->one_comma == lh.one_comma);

  // omit_empty_optional = false writes key =, which reads back as nullopt
  struct opt_box {
    std::optional<std::string> s_null;
    std::optional<std::string> s_empty;
    std::optional<int> i_null;
  };
  opt_box ob{std::nullopt, std::string(""), std::nullopt};
  auto ob_doc = to_ini(ob, {.omit_empty_optional = false});
  REQUIRE(ob_doc.has_value());
  CHECK(ob_doc->find("s_null =\n") != std::string::npos);
  CHECK(ob_doc->find("s_empty = \"\"\n") != std::string::npos);
  CHECK(ob_doc->find("i_null =\n") != std::string::npos);
  auto ob_back = from_ini<opt_box>(*ob_doc);
  REQUIRE(ob_back.has_value());
  CHECK(!ob_back->s_null.has_value());
  REQUIRE(ob_back->s_empty.has_value());
  CHECK(*ob_back->s_empty == "");
  CHECK(!ob_back->i_null.has_value());
}

TEST_CASE("ini comments, CRLF/BOM, colon delimiter, case-insensitive, merged sections, custom options") {
  struct app_cfg {
    std::string Host;
    uint16_t Port;
    bool Enabled;
    double Ratio;
    std::vector<int> Ids;
  };
  std::string_view crlf_ini =
      "\xEF\xBB\xBF"
      "; header comment\r\n"
      "# another comment\r\n"
      "host : example.com ; inline comment\r\n"
      "PORT: 8080\r\n"
      "enabled = YES # inline hash\r\n"
      "ratio = inf\r\n"
      "ids = 1\r\n"
      "ids = 2\r\n"
      "ids = 3\r\n";

  auto cfg = from_ini<app_cfg>(
      crlf_ini, {.allow_colon_delimiter = true, .case_insensitive_keys = true});
  REQUIRE(cfg.has_value());
  CHECK(cfg->Host == "example.com");
  CHECK(cfg->Port == 8080);
  CHECK(cfg->Enabled == true);
  CHECK(std::isinf(cfg->Ratio));
  CHECK(cfg->Ratio > 0);
  CHECK(cfg->Ids == std::vector<int>{1, 2, 3});

  // Reopened section merging + custom delimiter/separator
  struct split_root {
    ini_test::endpoint ep;
  };
  std::string_view reopened =
      "[ep]\n"
      "host = a.local\n"
      "[other]\n"
      "x = 1\n"
      "[ep]\n"
      "port = 443\n"
      "tls = on\n";
  auto sr = from_ini<split_root>(reopened);
  REQUIRE(sr.has_value());
  CHECK(sr->ep == ini_test::endpoint{"a.local", 443, true});

  // Custom delimiter & section_separator roundtrip
  struct colon_root {
    ini_test::nested_http http;
  };
  colon_root cr{{9090, {false, "/ca"}}};
  auto colon_doc = to_ini(cr, {.delimiter = ':',
                               .spaces_around_delimiter = false,
                               .section_separator = '/',
                               .blank_line_between_sections = false});
  REQUIRE(colon_doc.has_value());
  CHECK(colon_doc->find("[http/tls]\n") != std::string::npos);
  CHECK(colon_doc->find("listen_port:9090\n") != std::string::npos);
  auto colon_back = from_ini<colon_root>(
      *colon_doc, {.allow_colon_delimiter = true, .section_separator = '/'});
  REQUIRE(colon_back.has_value());
  CHECK(colon_back->http == cr.http);
}

TEST_CASE("ini meta_config, span, string_view, custom_codec, and error handling") {
  ini_test::auth_policy ap{"https://auth.local", 3600, 99};
  auto ap_ini = to_ini(ap);
  REQUIRE(ap_ini.has_value());
  CHECK(ap_ini->find("ttl_seconds = 3600") != std::string::npos);
  CHECK(ap_ini->find("internal_ver") == std::string::npos);
  auto ap_back = from_ini<ini_test::auth_policy>(*ap_ini);
  REQUIRE(ap_back.has_value());
  CHECK(ap_back->issuer_ == "https://auth.local");
  CHECK(ap_back->ttl_sec_ == 3600);
  CHECK(ap_back->internal_ver_ == 9);

  // Missing required & unknown field
  CHECK(from_ini<ini_test::auth_policy>("issuer = only\n").error().code ==
        errc::missing_required_field);
  CHECK(from_ini<ini_test::auth_policy>("issuer = a\nttl_seconds = 1\nextra = 2\n",
                                        {.allow_unknown_fields = false})
            .error()
            .code == errc::unknown_field);
  CHECK(from_ini<ini_test::auth_policy>(
            "issuer = a\nttl_seconds = 1\n[extra_sec]\nk = 1\n",
            {.allow_unknown_fields = false})
            .error()
            .code == errc::unknown_field);

  // Duplicate scalar key: overwrite vs reject
  using kv_map = std::map<std::string, int>;
  auto dup_ok = from_ini<kv_map>("a = 1\na = 2\n");
  REQUIRE(dup_ok.has_value());
  CHECK((*dup_ok)["a"] == 2);
  auto dup_err = from_ini<kv_map>("a = 1\na = 2\n",
                                  {.allow_duplicate_keys = false});
  REQUIRE(!dup_err.has_value());
  CHECK(dup_err.error().code == errc::duplicate_key);

  // Nested 2D array rejected cleanly with output buffer rollback
  struct nested_2d {
    std::vector<std::vector<int>> matrix;
  };
  std::string out = "keep";
  auto err_2d = to_ini(nested_2d{{{1, 2}}}, out);
  REQUIRE(!err_2d.has_value());
  CHECK(err_2d.error().code == errc::unsupported_type);
  CHECK(out == "keep");

  // std::string_view zero-copy & escaped rejection
  struct sv_box {
    std::string_view raw;
  };
  sv_box svb{};
  REQUIRE(from_ini(svb, "raw = hello\n").has_value());
  CHECK(svb.raw == "hello");
  CHECK(from_ini(svb, "raw = \"a\\nb\"\n").error().code ==
        errc::invalid_escape);

  // std::span & const span rejection
  int buf[3]{};
  struct span_box {
    std::span<int> s;
  };
  span_box sp{std::span<int>(buf, 3)};
  REQUIRE(from_ini(sp, "s = 10, 20, 30\n").has_value());
  CHECK(buf[0] == 10);
  CHECK(buf[1] == 20);
  CHECK(buf[2] == 30);
  CHECK(from_ini(sp, "s = 10, 20\n").error().code == errc::type_mismatch);

  struct const_span_box {
    std::span<const int> cs;
  };
  const_span_box csp{};
  CHECK(from_ini(csp, "cs = 1\n").error().code == errc::unsupported_type);

  // custom_codec member & root
  ini_test::custom_holder ch{"api", {250}};
  auto ch_doc = to_ini(ch);
  REQUIRE(ch_doc.has_value());
  CHECK(ch_doc->find("timeout = 250ms") != std::string::npos);
  auto ch_back = from_ini<ini_test::custom_holder>(*ch_doc);
  REQUIRE(ch_back.has_value());
  CHECK(*ch_back == ch);

  ini_test::duration_ms root_dur{500};
  auto rd_doc = to_ini(root_dur);
  REQUIRE(rd_doc.has_value());
  CHECK(*rd_doc == "500ms");
  auto rd_back = from_ini<ini_test::duration_ms>(*rd_doc);
  REQUIRE(rd_back.has_value());
  CHECK(*rd_back == root_dur);

  // Syntax & depth errors + describe(line:col)
  CHECK(from_ini<kv_map>("[unclosed\na = 1\n").error().code ==
        errc::invalid_table_header);
  CHECK(from_ini<kv_map>("[a..b]\nx = 1\n").error().code ==
        errc::invalid_table_header);
  CHECK(from_ini<kv_map>("no_equals\n").error().code == errc::expected_equals);
  CHECK(from_ini<kv_map>("= 1\n").error().code == errc::invalid_key);
  CHECK(from_ini<kv_map>("[a.b.c]\nx = 1\n", {.max_depth = 2}).error().code ==
        errc::max_depth_exceeded);

  struct s_box {
    std::string s;
  };
  CHECK(from_ini<s_box>("s = \"abc\n").error().code ==
        errc::unterminated_quote);

  std::string_view bad = "a = 1\nb = nope\n";
  auto bad_res = from_ini<kv_map>(bad);
  REQUIRE(!bad_res.has_value());
  auto desc = bad_res.error().describe(bad);
  CHECK(desc.find("[invalid_number]") != std::string::npos);
  CHECK(desc.find("line 2, col 5") != std::string::npos);
}

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
TEST_CASE("ini valueless variant returns invalid_argument cleanly") {
  std::variant<int, ini_test::valueless_box> valueless(1);
  try {
    valueless.emplace<1>(-1);
  }
  catch (const std::runtime_error&) {
  }
  REQUIRE(valueless.valueless_by_exception());

  struct holder {
    std::variant<int, ini_test::valueless_box> v;
  };
  holder h{valueless};
  std::string out = "prefix";
  auto r_field = to_ini(h, out);
  REQUIRE(!r_field.has_value());
  CHECK(r_field.error().code == errc::invalid_argument);
  CHECK(out == "prefix");
}
#endif
