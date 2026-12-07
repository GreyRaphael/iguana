#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "iguana/iguana.hpp"

namespace file_test {

struct temp_dir {
  std::filesystem::path dir;

  temp_dir() {
    static std::atomic<uint64_t> seq{0};
    const auto stamp = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto id = seq.fetch_add(1, std::memory_order_relaxed);
    std::error_code ec{};
    auto base = std::filesystem::temp_directory_path(ec);
    if (ec || base.empty()) {
      base = std::filesystem::path(".");
    }
    dir = base / ("iguana_test_file_" + std::to_string(stamp) + "_" +
                  std::to_string(id));
    std::filesystem::create_directories(dir, ec);
  }

  temp_dir(const temp_dir&) = delete;
  temp_dir& operator=(const temp_dir&) = delete;

  ~temp_dir() {
    std::error_code ec{};
    std::filesystem::remove_all(dir, ec);
  }

  [[nodiscard]] std::filesystem::path path(std::string_view name) const {
    return dir / std::filesystem::path(name);
  }
};

[[nodiscard]] std::string raw_read_bytes(const std::filesystem::path& p) {
  std::ifstream ifs(p, std::ios::in | std::ios::binary);
  REQUIRE(ifs.is_open());
  std::string out((std::istreambuf_iterator<char>(ifs)),
                  std::istreambuf_iterator<char>());
  return out;
}

void raw_write_bytes(const std::filesystem::path& p, std::string_view data) {
  std::ofstream ofs(p, std::ios::out | std::ios::binary | std::ios::trunc);
  REQUIRE(ofs.is_open());
  ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
  ofs.flush();
  REQUIRE(ofs.good());
}

enum class role { guest = 0, member = 1, admin = 2 };

struct endpoint {
  std::string host;
  uint16_t port;
  bool tls;
  bool operator==(const endpoint&) const = default;
};

struct service_config {
  std::string name;
  int32_t workers;
  double ratio;
  bool enabled;
  role access;
  std::vector<int32_t> ports;
  std::optional<std::string> note;
  endpoint primary;
  bool operator==(const service_config&) const = default;
};

struct toml_record {
  std::string service;
  iguana::toml::date created_date;
  iguana::toml::offset_datetime updated_at;
  endpoint backend;
  bool operator==(const toml_record&) const = default;
};

struct ini_config {
  std::string app_name;
  int32_t max_conn;
  bool debug;
  endpoint db;
  bool operator==(const ini_config&) const = default;
};

class pb_account {
 public:
  pb_account() = default;
  pb_account(int64_t id, std::string name, bool active)
      : id_(id), name_(std::move(name)), active_(active) {}

  int64_t id_{};
  std::string name_{};
  bool active_{};

  bool operator==(const pb_account&) const = default;
};

struct binary_payload {
  std::vector<std::byte> raw_bytes;
  std::string tagged_bin;
  uint32_t checksum;
  bool operator==(const binary_payload&) const = default;
};

struct tree_node {
  int32_t value{};
  std::unique_ptr<tree_node> next{};
};

struct non_default_constructible {
  int id;
  std::string label;
  explicit non_default_constructible(int v) : id(v), label("init") {}
  bool operator==(const non_default_constructible&) const = default;
};

struct large_item {
  int32_t index{};
  std::string key;
  double weight{};
  bool operator==(const large_item&) const = default;
};

struct large_dataset {
  std::string batch;
  std::vector<large_item> items;
  bool operator==(const large_dataset&) const = default;
};

}  // namespace file_test

template <>
struct refl::meta_config<file_test::pb_account> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&file_test::pb_account::id_>(iguana::pb::tag<1>,
                                               iguana::pb::zigzag),
      refl::field<&file_test::pb_account::name_>(iguana::pb::tag<2>),
      refl::field<&file_test::pb_account::active_>(iguana::pb::tag<3>));
};

template <>
struct refl::meta_config<file_test::binary_payload> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&file_test::binary_payload::raw_bytes>(iguana::pb::tag<1>),
      refl::field<&file_test::binary_payload::tagged_bin>(iguana::binary,
                                                          iguana::pb::tag<2>),
      refl::field<&file_test::binary_payload::checksum>(iguana::pb::tag<3>));
};

template <>
struct refl::meta_config<file_test::non_default_constructible> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&file_test::non_default_constructible::id>(),
      refl::field<&file_test::non_default_constructible::label>());
};

using namespace iguana;

namespace file_test {

// Compile-time C++20 Concept checks for formats and deserializable target types.
static_assert(codec::file_writable_format<json::format>);
static_assert(codec::file_readable_format<json::format>);
static_assert(codec::file_writable_format<json5::format>);
static_assert(codec::file_readable_format<json5::format>);
static_assert(codec::file_writable_format<yaml::format>);
static_assert(codec::file_readable_format<yaml::format>);
static_assert(codec::file_writable_format<toml::format>);
static_assert(codec::file_readable_format<toml::format>);
static_assert(codec::file_writable_format<ini::format>);
static_assert(codec::file_readable_format<ini::format>);
static_assert(codec::file_writable_format<pb::format>);
static_assert(codec::file_readable_format<pb::format>);
static_assert(codec::file_writable_format<msgpack::format>);
static_assert(codec::file_readable_format<msgpack::format>);
static_assert(codec::file_writable_format<cbor::format>);
static_assert(codec::file_readable_format<cbor::format>);

static_assert(codec::file_writable_format<string::format>);
static_assert(!codec::file_readable_format<string::format>);

static_assert(!codec::file_deserializable<std::string_view>);
static_assert(!codec::file_deserializable<const std::string_view&>);
static_assert(!codec::file_deserializable<std::span<const std::byte>>);
static_assert(!codec::file_deserializable<std::span<const std::byte, 4>>);
static_assert(codec::file_deserializable<std::string>);
static_assert(codec::file_deserializable<std::vector<std::byte>>);
static_assert(codec::file_deserializable<service_config>);
static_assert(codec::file_deserializable<non_default_constructible>);
static_assert(codec::file_deserializable<tree_node>);

template <typename T>
concept can_from_file_json_ret =
    requires(const std::filesystem::path& p) { from_file_json<T>(p); };

template <typename T>
concept can_from_file_json_inplace =
    requires(T& v, const std::filesystem::path& p) { from_file_json(v, p); };

template <typename Format, typename T>
concept can_generic_from_file_ret =
    requires(const std::filesystem::path& p) { from_file<Format, T>(p); };

template <typename Format, typename T>
concept can_generic_from_file_inplace =
    requires(T& v, const std::filesystem::path& p) { from_file<Format>(v, p); };

static_assert(!can_from_file_json_ret<std::string_view>);
static_assert(!can_from_file_json_inplace<std::string_view>);
static_assert(!can_from_file_json_ret<std::span<const std::byte>>);
static_assert(!can_from_file_json_inplace<std::span<const std::byte>>);
static_assert(!can_from_file_json_ret<non_default_constructible>);
static_assert(can_from_file_json_inplace<non_default_constructible>);
static_assert(can_from_file_json_ret<service_config>);
static_assert(can_from_file_json_inplace<service_config>);

static_assert(!can_generic_from_file_ret<json::format, std::string_view>);
static_assert(!can_generic_from_file_inplace<pb::format, std::span<const std::byte>>);
static_assert(!can_generic_from_file_ret<string::format, service_config>);
static_assert(!can_generic_from_file_inplace<string::format, service_config>);
static_assert(can_generic_from_file_ret<cbor::format, service_config>);

template <typename T>
concept can_all_formats_reject_borrowing_view =
    !requires(T& v, const std::filesystem::path& p) { from_file_json(v, p); } &&
    !requires(T& v, const std::filesystem::path& p) { from_file_json5(v, p); } &&
    !requires(T& v, const std::filesystem::path& p) { from_file_yaml(v, p); } &&
    !requires(T& v, const std::filesystem::path& p) { from_file_toml(v, p); } &&
    !requires(T& v, const std::filesystem::path& p) { from_file_ini(v, p); } &&
    !requires(T& v, const std::filesystem::path& p) { from_file_pb(v, p); } &&
    !requires(T& v, const std::filesystem::path& p) {
      from_file_msgpack(v, p);
    } &&
    !requires(T& v, const std::filesystem::path& p) { from_file_cbor(v, p); };

static_assert(can_all_formats_reject_borrowing_view<std::string_view>);
static_assert(can_all_formats_reject_borrowing_view<std::span<const std::byte>>);

}  // namespace file_test

TEST_CASE("file roundtrip json and json5") {
  file_test::temp_dir tmp;
  const file_test::service_config src{
      "gateway-α",
      8,
      0.75,
      true,
      file_test::role::admin,
      {80, 443, 8443},
      "primary edge",
      {"127.0.0.1", 8443, true},
  };

  SUBCASE("json pretty and comments") {
    const auto p = tmp.path("config.json");
    REQUIRE(to_file_json(src, p, {.pretty = true, .indent = 2}).has_value());

    const std::string raw = file_test::raw_read_bytes(p);
    CHECK(raw.find('\n') != std::string::npos);

    auto back1 = from_file_json<file_test::service_config>(p);
    REQUIRE(back1.has_value());
    CHECK(*back1 == src);

    file_test::service_config back2{};
    REQUIRE(from_file_json(back2, p).has_value());
    CHECK(back2 == src);

    const auto p_comments = tmp.path("comments.json");
    file_test::raw_write_bytes(
        p_comments,
        "{\n"
        "  // line comment\n"
        "  \"name\": \"commented\",\n"
        "  \"workers\": 4,\n"
        "  \"ratio\": 0.5,\n"
        "  \"enabled\": false,\n"
        "  \"access\": \"member\",\n"
        "  \"ports\": [8080,], /* trailing comma */\n"
        "  \"note\": null,\n"
        "  \"primary\": {\"host\": \"localhost\", \"port\": 8080, \"tls\": false}\n"
        "}\n");
    auto commented = from_file_json<file_test::service_config>(
        p_comments, {.allow_comments = true, .allow_trailing_commas = true});
    REQUIRE(commented.has_value());
    CHECK(commented->name == "commented");
    CHECK(commented->ports == std::vector<int32_t>{8080});
    CHECK(!commented->note.has_value());
  }

  SUBCASE("json5 roundtrip and BOM file") {
    const auto p = tmp.path("config.json5");
    REQUIRE(to_file_json5(src, p, {.pretty = true, .trailing_commas = true})
                .has_value());

    auto back1 = from_file_json5<file_test::service_config>(p);
    REQUIRE(back1.has_value());
    CHECK(*back1 == src);

    file_test::service_config back2{};
    REQUIRE(from_file_json5(back2, p).has_value());
    CHECK(back2 == src);

    const auto p_bom = tmp.path("bom.json5");
    file_test::raw_write_bytes(
        p_bom,
        "\xEF\xBB\xBF"
        "// JSON5 with UTF-8 BOM\n"
        "{\n"
        "  name: 'bom-node',\n"
        "  workers: 0x10,\n"
        "  ratio: .25,\n"
        "  enabled: true,\n"
        "  access: 'guest',\n"
        "  ports: [9000,],\n"
        "  note: 'ok',\n"
        "  primary: { host: '10.0.0.1', port: 9000, tls: true, },\n"
        "}\n");
    auto bom_cfg = from_file_json5<file_test::service_config>(p_bom);
    REQUIRE(bom_cfg.has_value());
    CHECK(bom_cfg->name == "bom-node");
    CHECK(bom_cfg->workers == 16);
    CHECK(bom_cfg->ratio == doctest::Approx(0.25));
    CHECK(bom_cfg->access == file_test::role::guest);
  }
}

TEST_CASE("file roundtrip yaml, toml, and ini") {
  file_test::temp_dir tmp;

  SUBCASE("yaml") {
    const file_test::service_config src{
        "yaml-svc",
        12,
        1.5,
        true,
        file_test::role::member,
        {8000, 8001},
        std::nullopt,
        {"yaml.local", 8000, false},
    };
    const auto p = tmp.path("config.yaml");
    REQUIRE(to_file_yaml(src, p).has_value());

    auto back1 = from_file_yaml<file_test::service_config>(p);
    REQUIRE(back1.has_value());
    CHECK(*back1 == src);

    file_test::service_config back2{};
    back2.note = "stale";
    REQUIRE(from_file_yaml(back2, p).has_value());
    CHECK(back2 == src);
  }

  SUBCASE("toml") {
    const file_test::toml_record src{
        "billing",
        iguana::toml::date{2026, 12, 7},
        iguana::toml::offset_datetime{{2026, 12, 7}, {22, 55, 30, 0}, 480},
        {"db.internal", 5432, true},
    };
    const auto p = tmp.path("record.toml");
    REQUIRE(to_file_toml(src, p, {.prefer_inline_tables = false}).has_value());

    auto back1 = from_file_toml<file_test::toml_record>(p);
    REQUIRE(back1.has_value());
    CHECK(*back1 == src);

    file_test::toml_record back2{};
    REQUIRE(from_file_toml(back2, p).has_value());
    CHECK(back2 == src);
  }

  SUBCASE("ini") {
    const file_test::ini_config src{
        "edge-daemon",
        256,
        true,
        {"192.168.1.10", 3306, false},
    };
    const auto p = tmp.path("app.ini");
    REQUIRE(to_file_ini(src, p, {.delimiter = ':'}).has_value());

    auto back1 = from_file_ini<file_test::ini_config>(
        p, {.allow_colon_delimiter = true});
    REQUIRE(back1.has_value());
    CHECK(*back1 == src);

    file_test::ini_config back2{};
    REQUIRE(from_file_ini(back2, p, {.allow_colon_delimiter = true})
                .has_value());
    CHECK(back2 == src);
  }
}

TEST_CASE("file roundtrip pb, msgpack, and cbor including binary bytes") {
  file_test::temp_dir tmp;

  const file_test::pb_account acc{-9876543210LL, "alice", true};
  SUBCASE("pb account") {
    const auto p = tmp.path("account.pb");
    REQUIRE(to_file_pb(acc, p).has_value());

    auto back1 = from_file_pb<file_test::pb_account>(p);
    REQUIRE(back1.has_value());
    CHECK(*back1 == acc);

    file_test::pb_account back2{};
    REQUIRE(from_file_pb(back2, p).has_value());
    CHECK(back2 == acc);
  }

  // Include 0x00, 0x0A, 0x0D, 0x1A (Ctrl+Z on Windows), 0xFF to verify binary mode.
  const std::string bin_str("\x00\x0A\x0D\x1A\xFFhello\x00world\r\n", 18);
  const file_test::binary_payload bin_src{
      {std::byte{0x00}, std::byte{0x0A}, std::byte{0x0D}, std::byte{0x1A},
       std::byte{0x7F}, std::byte{0xFF}},
      bin_str,
      0xDEADBEEFu,
  };

  SUBCASE("pb binary payload") {
    const auto p = tmp.path("payload.pb");
    REQUIRE(to_file_pb(bin_src, p).has_value());
    auto back = from_file_pb<file_test::binary_payload>(p);
    REQUIRE(back.has_value());
    CHECK(*back == bin_src);
  }

  SUBCASE("msgpack default and struct_as_array") {
    const auto p_map = tmp.path("payload_map.mp");
    REQUIRE(to_file_msgpack(bin_src, p_map).has_value());
    auto back_map = from_file_msgpack<file_test::binary_payload>(p_map);
    REQUIRE(back_map.has_value());
    CHECK(*back_map == bin_src);

    const auto p_arr = tmp.path("payload_arr.mp");
    REQUIRE(to_file_msgpack(bin_src, p_arr, {.struct_as_array = true})
                .has_value());
    file_test::binary_payload back_arr{};
    REQUIRE(from_file_msgpack(back_arr, p_arr, {.struct_as_array = true})
                .has_value());
    CHECK(back_arr == bin_src);
  }

  SUBCASE("cbor deterministic") {
    const auto p = tmp.path("payload.cbor");
    REQUIRE(to_file_cbor(bin_src, p, {.deterministic = true}).has_value());

    auto back1 = from_file_cbor<file_test::binary_payload>(p);
    REQUIRE(back1.has_value());
    CHECK(*back1 == bin_src);

    file_test::binary_payload back2{};
    REQUIRE(from_file_cbor(back2, p).has_value());
    CHECK(back2 == bin_src);
  }
}

TEST_CASE("to_file_string and self-referential tree roundtrip") {
  file_test::temp_dir tmp;
  const file_test::endpoint ep{"localhost", 9090, true};

  const auto p_plain = tmp.path("debug_plain.txt");
  REQUIRE(to_file_string(ep, p_plain).has_value());
  CHECK(file_test::raw_read_bytes(p_plain) == to_string(ep));

  const auto p_pretty = tmp.path("debug_pretty.txt");
  REQUIRE(to_file_string(ep, p_pretty, {.pretty = true}).has_value());
  CHECK(file_test::raw_read_bytes(p_pretty) == to_string(ep, {.pretty = true}));

  const auto p_ptr = tmp.path("debug_ptr.txt");
  REQUIRE(to_file_string(&ep, p_ptr).has_value());
  CHECK(file_test::raw_read_bytes(p_ptr) == to_string(&ep));

  const file_test::endpoint* null_ep = nullptr;
  const auto p_null = tmp.path("debug_null.txt");
  REQUIRE(to_file_string(null_ep, p_null).has_value());
  CHECK(file_test::raw_read_bytes(p_null) == "nullptr");

  // Recursive self-referential tree structure must compile and roundtrip cleanly.
  file_test::tree_node root{1, std::make_unique<file_test::tree_node>()};
  root.next->value = 2;
  const auto p_tree = tmp.path("tree.json");
  REQUIRE(to_file_json(root, p_tree).has_value());
  auto tree_back = from_file_json<file_test::tree_node>(p_tree);
  REQUIRE(tree_back.has_value());
  CHECK(tree_back->value == 1);
  REQUIRE(tree_back->next != nullptr);
  CHECK(tree_back->next->value == 2);
  CHECK(tree_back->next->next == nullptr);
}

TEST_CASE("generic to_file / from_file and monadic chaining") {
  file_test::temp_dir tmp;
  const file_test::endpoint src{"generic.host", 443, true};
  const auto p = tmp.path("generic.cbor");

  auto chained =
      to_file<cbor::format>(src, p).and_then(
          [&p]() { return from_file<cbor::format, file_test::endpoint>(p); });
  REQUIRE(chained.has_value());
  CHECK(*chained == src);

  file_test::endpoint out{};
  REQUIRE(from_file<cbor::format>(out, p).has_value());
  CHECK(out == src);
}

TEST_CASE("path interoperability across string types and UTF-8 u8 paths") {
  file_test::temp_dir tmp;
  const file_test::endpoint src{"utf8-host", 7777, false};

  const std::filesystem::path fs_p = tmp.path("fs_path.json");
  const std::string str_p = fs_p.string();
  const char* cstr_p = str_p.c_str();
  const std::string_view sv_p = str_p;

  REQUIRE(to_file_json(src, cstr_p).has_value());
  auto r_str = from_file_json<file_test::endpoint>(str_p);
  REQUIRE(r_str.has_value());
  CHECK(*r_str == src);

  auto r_sv = from_file_json<file_test::endpoint>(sv_p);
  REQUIRE(r_sv.has_value());
  CHECK(*r_sv == src);

  auto r_fs = from_file_json<file_test::endpoint>(fs_p);
  REQUIRE(r_fs.has_value());
  CHECK(*r_fs == src);

  const std::filesystem::path u8_p = tmp.dir / std::filesystem::path(u8"配置_测试.json");
  REQUIRE(to_file_json(src, u8_p).has_value());
  auto r_u8 = from_file_json<file_test::endpoint>(u8_p);
  REQUIRE(r_u8.has_value());
  CHECK(*r_u8 == src);
}

TEST_CASE("overwrite truncation and large file chunked read (>8192 bytes)") {
  file_test::temp_dir tmp;

  SUBCASE("overwrite truncates longer previous file") {
    const auto p = tmp.path("overwrite.json");
    const file_test::service_config long_cfg{
        std::string(2000, 'X'),
        100,
        2.5,
        true,
        file_test::role::admin,
        {1, 2, 3, 4, 5},
        std::string(500, 'Y'),
        {"long.example.com", 8443, true},
    };
    const file_test::endpoint short_ep{"a", 1, false};

    REQUIRE(to_file_json(long_cfg, p, {.pretty = true}).has_value());
    const auto long_size = std::filesystem::file_size(p);
    CHECK(long_size > 2500);

    REQUIRE(to_file_json(short_ep, p).has_value());
    const auto short_size = std::filesystem::file_size(p);
    CHECK(short_size < 64);

    auto back = from_file_json<file_test::endpoint>(p);
    REQUIRE(back.has_value());
    CHECK(*back == short_ep);
  }

  SUBCASE("large dataset exceeding 8192-byte chunk size") {
    file_test::large_dataset ds;
    ds.batch = "bulk-2026";
    ds.items.reserve(400);
    for (int32_t i = 0; i < 400; ++i) {
      ds.items.push_back(
          {i, "item-key-" + std::to_string(i) + "-padding-payload", i * 0.25});
    }

    const auto p_json = tmp.path("large.json");
    REQUIRE(to_file_json(ds, p_json).has_value());
    CHECK(std::filesystem::file_size(p_json) > 16384);
    auto json_back = from_file_json<file_test::large_dataset>(p_json);
    REQUIRE(json_back.has_value());
    CHECK(*json_back == ds);

    const auto p_mp = tmp.path("large.mp");
    REQUIRE(to_file_msgpack(ds, p_mp).has_value());
    CHECK(std::filesystem::file_size(p_mp) > 8192);
    auto mp_back = from_file_msgpack<file_test::large_dataset>(p_mp);
    REQUIRE(mp_back.has_value());
    CHECK(*mp_back == ds);
  }
}

TEST_CASE("file errors, non-clobbering guarantees, and edge cases") {
  file_test::temp_dir tmp;

  SUBCASE("empty path") {
    const file_test::endpoint ep{"h", 80, false};
    auto w = to_file_json(ep, "");
    CHECK(!w.has_value());
    CHECK(w.error().code == errc::file_open_failed);

    auto r = from_file_json<file_test::endpoint>("");
    CHECK(!r.has_value());
    CHECK(r.error().code == errc::file_open_failed);
  }

  SUBCASE("nonexistent file preserves target value") {
    file_test::endpoint dst{"preserve-me", 1234, true};
    auto r = from_file_json(dst, tmp.path("does_not_exist.json"));
    CHECK(!r.has_value());
    CHECK(r.error().code == errc::file_open_failed);
    CHECK(dst == file_test::endpoint{"preserve-me", 1234, true});
  }

  SUBCASE("missing parent directory on write") {
    const file_test::endpoint ep{"h", 80, false};
    auto w = to_file_json(ep, tmp.dir / "no_such_dir" / "out.json");
    CHECK(!w.has_value());
    CHECK(w.error().code == errc::file_open_failed);
  }

  SUBCASE("directory path rejected for both read and write") {
    const file_test::endpoint ep{"h", 80, false};
    auto w = to_file_json(ep, tmp.dir);
    CHECK(!w.has_value());
    CHECK(w.error().code == errc::file_open_failed);

    auto r = from_file_json<file_test::endpoint>(tmp.dir);
    CHECK(!r.has_value());
    CHECK(r.error().code == errc::file_open_failed);
  }

  SUBCASE("serialization failure does not create or clobber target file") {
    const file_test::service_config bad_nan{
        "bad",
        1,
        std::numeric_limits<double>::quiet_NaN(),
        true,
        file_test::role::guest,
        {},
        std::nullopt,
        {"h", 1, false},
    };

    const auto p_new = tmp.path("should_not_exist.json");
    auto w_new = to_file_json(bad_nan, p_new);
    CHECK(!w_new.has_value());
    CHECK(w_new.error().code == errc::invalid_number);
    CHECK(!std::filesystem::exists(p_new));

    const auto p_existing = tmp.path("keep_intact.json");
    constexpr std::string_view original = R"({"host":"keep","port":9,"tls":false})";
    file_test::raw_write_bytes(p_existing, original);

    auto w_existing = to_file_json(bad_nan, p_existing);
    CHECK(!w_existing.has_value());
    CHECK(w_existing.error().code == errc::invalid_number);
    CHECK(file_test::raw_read_bytes(p_existing) == original);
  }

  SUBCASE("syntax error preserves parser error code and offset") {
    const auto p_bad = tmp.path("bad.json");
    constexpr std::string_view bad_json = R"({"host":"ok","port":"not_int"})";
    file_test::raw_write_bytes(p_bad, bad_json);

    auto r = from_file_json<file_test::endpoint>(p_bad);
    REQUIRE(!r.has_value());
    CHECK(r.error().code == errc::invalid_number);
    CHECK(r.error().offset == bad_json.find("\"not_int\""));
  }

  SUBCASE("zero-byte empty files") {
    const auto p_empty = tmp.path("empty.dat");
    file_test::raw_write_bytes(p_empty, "");
    REQUIRE(std::filesystem::file_size(p_empty) == 0);

    auto r_json = from_file_json<file_test::endpoint>(p_empty);
    CHECK(!r_json.has_value());
    CHECK(r_json.error().code == errc::unexpected_eof);

    auto r_pb = from_file_pb<file_test::pb_account>(p_empty);
    REQUIRE(r_pb.has_value());
    CHECK(*r_pb == file_test::pb_account{});

    auto r_toml = from_file_toml<file_test::ini_config>(p_empty);
    REQUIRE(r_toml.has_value());
    CHECK(*r_toml == file_test::ini_config{});

    auto r_ini = from_file_ini<file_test::ini_config>(p_empty);
    REQUIRE(r_ini.has_value());
    CHECK(*r_ini == file_test::ini_config{});
  }

  SUBCASE("in-place from_file supports non-default-constructible type") {
    const auto p = tmp.path("ndc.json");
    const file_test::non_default_constructible src{42};
    REQUIRE(to_file_json(src, p).has_value());

    file_test::non_default_constructible dst{0};
    REQUIRE(from_file_json(dst, p).has_value());
    CHECK(dst.id == 42);
    CHECK(dst.label == "init");
  }
}
