#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
#include <stdexcept>
#endif

#include "iguana/yaml.hpp"

namespace yaml_test {

enum class log_level { debug = 0, info = 1, warn = 2, error = 3 };

struct endpoint {
  std::string host;
  uint16_t port;
  bool tls;
  bool operator==(const endpoint&) const = default;
};

struct server_config {
  std::string name;
  log_level level;
  endpoint primary;
  std::vector<endpoint> replicas;
  std::vector<std::vector<int>> matrix;
  std::map<std::string, std::vector<std::string>> routes;
  std::optional<std::string> description;
  std::optional<int> disabled_opt;
  std::unique_ptr<endpoint> backup;
  std::array<int, 3> weights;
  std::tuple<int, std::string> tag_pair;
  std::variant<int, std::string, endpoint> extra;
};

struct tricky_strings {
  std::string empty;
  std::string bool_word;
  std::string null_word;
  std::string tilde;
  std::string num_str;
  std::string colon_space;
  std::string hash_space;
  std::string lead_space;
  std::string trail_space;
  std::string dash_lead;
  std::string multiline;
  std::string quotes;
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
  int internal_ver_{5};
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

}  // namespace yaml_test

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
template <>
struct refl::meta_config<yaml_test::valueless_box> {
  static constexpr auto fields =
      std::make_tuple(refl::field<&yaml_test::valueless_box::x>());
};
#endif

template <>
struct refl::meta_config<yaml_test::auth_policy> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&yaml_test::auth_policy::issuer_>(
          refl::alias<"issuer">, refl::required),
      refl::field<&yaml_test::auth_policy::ttl_sec_>(
          refl::alias<"ttl_seconds">, refl::required),
      refl::field<&yaml_test::auth_policy::internal_ver_>(refl::skip));
};

using namespace iguana;

TEST_CASE("yaml full nested struct, sequence, map, optional, variant roundtrip") {
  yaml_test::server_config src{
      "gateway",
      yaml_test::log_level::warn,
      {"127.0.0.1", 8080, true},
      {{"10.0.0.1", 8081, false}, {"10.0.0.2", 8082, true}},
      {{1, 2}, {3, 4, 5}},
      {{"api", {"/v1", "/v2"}}, {"health", {"/ping"}}},
      std::string("main gateway"),
      std::nullopt,
      std::make_unique<yaml_test::endpoint>(
          yaml_test::endpoint{"backup.local", 9000, false}),
      {10, 20, 30},
      {7, "prod"},
      yaml_test::endpoint{"extra.host", 7070, true}};

  auto yml = to_yaml(src);
  REQUIRE(yml.has_value());

  auto dst = from_yaml<yaml_test::server_config>(*yml);
  REQUIRE(dst.has_value());
  CHECK(dst->name == src.name);
  CHECK(dst->level == src.level);
  CHECK(dst->primary == src.primary);
  CHECK(dst->replicas == src.replicas);
  CHECK(dst->matrix == src.matrix);
  CHECK(dst->routes == src.routes);
  CHECK(dst->description == src.description);
  CHECK(!dst->disabled_opt.has_value());
  REQUIRE(dst->backup != nullptr);
  CHECK(*dst->backup == *src.backup);
  CHECK(dst->weights == src.weights);
  CHECK(dst->tag_pair == src.tag_pair);
  REQUIRE(std::holds_alternative<yaml_test::endpoint>(dst->extra));
  CHECK(std::get<yaml_test::endpoint>(dst->extra) ==
        std::get<yaml_test::endpoint>(src.extra));
}

TEST_CASE("yaml smart quoting lossless roundtrip") {
  yaml_test::tricky_strings src{
      "",         "true",     "null",      "~",         "123.45",
      "a: b",     "val #cmt", " leading",  "trailing ", "-item",
      "l1\nl2\t", "it's \"ok\""};

  auto yml = serialize<yaml::format>(src);
  REQUIRE(yml.has_value());

  auto dst = deserialize<yaml::format, yaml_test::tricky_strings>(*yml);
  REQUIRE(dst.has_value());
  CHECK(*dst == src);
}

TEST_CASE("yaml CRLF, comments, doc markers, flow syntax, zero-indent seq") {
  // Windows CRLF line endings + comments + --- / ... + flow + zero-indent seq
  std::string crlf_yaml =
      "\xEF\xBB\xBF"
      "---\r\n"
      "# header comment\r\n"
      "host: 'example''s.com'\r\n"
      "port: 443 # inline comment\r\n"
      "tls: yes\r\n"
      "...\r\n"
      "ignored_after_doc_end: 1\r\n";

  auto ep = from_yaml<yaml_test::endpoint>(crlf_yaml);
  REQUIRE(ep.has_value());
  CHECK(ep->host == "example's.com");
  CHECK(ep->port == 443);
  CHECK(ep->tls == true);

  struct flow_doc {
    std::vector<int> nums;
    std::map<std::string, int> kv;
    yaml_test::endpoint ep;
    std::vector<int> zero_indent;
    std::string uni;
  };
  std::string_view mixed =
      "nums: [1, 2, 3]\r\n"
      "kv: {a: 10, b: 20}\r\n"
      "ep: {host: h1, port: 80, tls: false}\r\n"
      "zero_indent:\r\n"
      "- 7\r\n"
      "- 8\r\n"
      "uni: \"\\u4E2D\\u6587\\uD83D\\uDE00\"\r\n";
  auto fd = from_yaml<flow_doc>(mixed);
  REQUIRE(fd.has_value());
  CHECK(fd->nums == std::vector<int>{1, 2, 3});
  CHECK(fd->kv["a"] == 10);
  CHECK(fd->kv["b"] == 20);
  CHECK(fd->ep == yaml_test::endpoint{"h1", 80, false});
  CHECK(fd->zero_indent == std::vector<int>{7, 8});
  CHECK(fd->uni == "\xE4\xB8\xAD\xE6\x96\x87\xF0\x9F\x98\x80");
}

TEST_CASE("yaml meta_config, required fields, unknown fields, and errors") {
  yaml_test::auth_policy ap{"https://auth.local", 3600, 99};
  auto yml = to_yaml(ap);
  REQUIRE(yml.has_value());
  CHECK(yml->find("issuer: https://auth.local") != std::string::npos);
  CHECK(yml->find("ttl_seconds: 3600") != std::string::npos);
  CHECK(yml->find("internal_ver") == std::string::npos);

  // Unknown inline + unknown nested subtree skipped
  std::string_view with_extra =
      "issuer: https://auth.local\n"
      "unknown_inline: [1, 2, 3]\n"
      "unknown_block:\n"
      "  nested_a: 1\n"
      "  nested_list:\n"
      "    - x\n"
      "    - y\n"
      "ttl_seconds: 1800\n";
  auto parsed = from_yaml<yaml_test::auth_policy>(with_extra);
  REQUIRE(parsed.has_value());
  CHECK(parsed->issuer_ == "https://auth.local");
  CHECK(parsed->ttl_sec_ == 1800);
  CHECK(parsed->internal_ver_ == 5);

  // Strict unknown field rejection
  auto strict_err = from_yaml<yaml_test::auth_policy>(
      with_extra, {.allow_unknown_fields = false});
  CHECK(!strict_err.has_value());
  CHECK(strict_err.error().code == errc::unknown_field);

  // Missing required field
  auto missing_req = from_yaml<yaml_test::auth_policy>("issuer: only\n");
  CHECK(!missing_req.has_value());
  CHECK(missing_req.error().code == errc::missing_required_field);
  CHECK(missing_req.error().message == "ttl_seconds");

  // Tab indentation error
  auto tab_err = from_yaml<yaml_test::endpoint>("host: a\n\tport: 80\n");
  CHECK(!tab_err.has_value());
  CHECK(tab_err.error().code == errc::invalid_indentation);

  // Unterminated quote error
  auto quote_err = from_yaml<yaml_test::endpoint>("host: \"abc\nport: 80\n");
  CHECK(!quote_err.has_value());
  CHECK(quote_err.error().code == errc::unterminated_quote);

  // Max depth error
  std::vector<std::vector<std::vector<int>>> deep;
  auto depth_err = from_yaml(deep, "[[[1]]]", {.max_depth = 2});
  CHECK(!depth_err.has_value());
  CHECK(depth_err.error().code == errc::max_depth_exceeded);
}

TEST_CASE("yaml vector<bool> roundtrip") {
  const std::vector<bool> src{true, false, true};
  auto yml = to_yaml(src);
  REQUIRE(yml.has_value());
  auto back = from_yaml<std::vector<bool>>(*yml);
  REQUIRE(back.has_value());
  CHECK(*back == src);
}

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
TEST_CASE("yaml valueless variant returns invalid_argument cleanly") {
  std::variant<int, yaml_test::valueless_box> valueless(1);
  try {
    valueless.emplace<1>(-1);
  }
  catch (const std::runtime_error&) {
  }
  REQUIRE(valueless.valueless_by_exception());

  auto r_root = to_yaml(valueless);
  REQUIRE(!r_root.has_value());
  CHECK(r_root.error().code == errc::invalid_argument);

  struct holder {
    std::variant<int, yaml_test::valueless_box> v;
  };
  holder h{valueless};
  auto r_field = to_yaml(h);
  REQUIRE(!r_field.has_value());
  CHECK(r_field.error().code == errc::invalid_argument);

  std::vector<std::variant<int, yaml_test::valueless_box>> seq{valueless};
  auto r_seq = to_yaml(seq);
  REQUIRE(!r_seq.has_value());
  CHECK(r_seq.error().code == errc::invalid_argument);
}
#endif
