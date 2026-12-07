#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "iguana/iguana.hpp"

// 1. Zero-macro C++20 aggregate struct: works seamlessly across JSON, YAML, PB.
struct ServerConfig {
  std::string name;
  uint16_t port;
  bool tls;
  std::vector<std::string> tags;
  std::optional<std::string> notes;
};

// 2. Non-aggregate class with non-invasive meta_config<T> customization.
class Account {
 public:
  Account() = default;
  Account(int64_t id, std::string username, std::string secret_token)
      : id_(id),
        username_(std::move(username)),
        secret_token_(std::move(secret_token)) {}

  int64_t id() const { return id_; }
  const std::string& username() const { return username_; }
  const std::string& secret_token() const { return secret_token_; }

 private:
  friend struct refl::meta_config<Account>;
  int64_t id_{};
  std::string username_{};
  std::string secret_token_{"local_only"};
};

template <>
struct refl::meta_config<Account> {
  static constexpr auto fields = std::make_tuple(
      refl::field<&Account::id_>(refl::alias<"user_id">, refl::required,
                                 iguana::pb::tag<1>, iguana::pb::zigzag),
      refl::field<&Account::username_>(refl::required, iguana::pb::tag<2>),
      refl::field<&Account::secret_token_>(refl::skip));
};

int main() {
  ServerConfig cfg{"edge-node", 8443, true, {"prod", "cn-east"}, std::nullopt};

  // JSON
  auto json_res = iguana::to_json(cfg, {.pretty = true});
  if (!json_res) {
    std::cerr << json_res.error().describe() << '\n';
    return 1;
  }
  std::cout << "=== JSON ===\n" << *json_res << "\n\n";

  // JSON5 (comments, unquoted keys, hex numbers, trailing commas)
  std::string_view json5_input = R"({
    // JSON5 server config
    name: 'edge-json5',
    port: 0x20FB, // 8443
    tls: true,
    tags: ['prod', 'cn-east',],
  })";
  auto json5_cfg = iguana::from_json5<ServerConfig>(json5_input);
  if (!json5_cfg) {
    std::cerr << json5_cfg.error().describe(json5_input) << '\n';
    return 1;
  }
  std::cout << "=== JSON5 Decoded ===\nname=" << json5_cfg->name
            << ", port=" << json5_cfg->port << "\n\n";

  // MessagePack (Map mode & compact Array mode)
  auto mp_map = iguana::to_msgpack(cfg);
  auto mp_arr = iguana::to_msgpack(cfg, {.struct_as_array = true});
  auto mp_back =
      mp_arr.and_then([](const std::string& bin) {
        return iguana::from_msgpack<ServerConfig>(bin,
                                                  {.struct_as_array = true});
      });
  if (!mp_map || !mp_back) {
    std::cerr << "MessagePack roundtrip failed\n";
    return 1;
  }
  std::cout << "=== MessagePack ===\nmap_bytes=" << mp_map->size()
            << ", array_bytes=" << mp_arr->size()
            << ", decoded_name=" << mp_back->name << "\n\n";

  // CBOR (RFC 8949 + deterministic canonical float shrinking)
  auto cbor_back =
      iguana::to_cbor(cfg, {.deterministic = true})
          .and_then([](const std::string& bin) {
            std::cout << "=== CBOR ===\nencoded_bytes=" << bin.size() << '\n';
            return iguana::from_cbor<ServerConfig>(bin);
          });
  if (!cbor_back) {
    std::cerr << cbor_back.error().describe() << '\n';
    return 1;
  }
  std::cout << "decoded_name=" << cbor_back->name << "\n\n";

  // YAML
  auto yaml_res = iguana::to_yaml(cfg);
  if (!yaml_res) {
    std::cerr << yaml_res.error().describe() << '\n';
    return 1;
  }
  std::cout << "=== YAML ===\n" << *yaml_res << "\n";

  // TOML
  auto toml_res = iguana::to_toml(cfg);
  auto toml_back = toml_res.and_then([](const std::string& doc) {
    std::cout << "=== TOML ===\n" << doc << '\n';
    return iguana::from_toml<ServerConfig>(doc);
  });
  if (!toml_back) {
    std::cerr << toml_back.error().describe() << '\n';
    return 1;
  }
  std::cout << "decoded_toml_name=" << toml_back->name << "\n\n";

  // INI
  auto ini_res = iguana::to_ini(cfg);
  auto ini_back = ini_res.and_then([](const std::string& doc) {
    std::cout << "=== INI ===\n" << doc << '\n';
    return iguana::from_ini<ServerConfig>(doc);
  });
  if (!ini_back) {
    std::cerr << ini_back.error().describe() << '\n';
    return 1;
  }
  std::cout << "decoded_ini_name=" << ini_back->name << "\n\n";

  // Protobuf + monadic chaining
  Account acc{1001, "alice", "do_not_serialize"};
  auto pb_roundtrip =
      iguana::serialize<iguana::pb::format>(acc)
          .and_then([](const std::string& bytes) {
            return iguana::deserialize<iguana::pb::format, Account>(bytes);
          });
  if (!pb_roundtrip) {
    std::cerr << pb_roundtrip.error().describe() << '\n';
    return 1;
  }
  std::cout << "=== Protobuf Roundtrip ===\n"
            << "id=" << pb_roundtrip->id()
            << ", username=" << pb_roundtrip->username() << "\n\n";

  std::cout << "=== Generated .proto ===\n"
            << iguana::pb::to_proto<Account>("Account") << '\n';

  // Error reporting with exact offset + line/col
  std::string_view bad_json = "{\n  \"name\": \"ok\",\n  \"port\": \"bad\"\n}";
  auto bad = iguana::from_json<ServerConfig>(bad_json);
  if (!bad) {
    std::cout << "=== Expected Error ===\n"
              << bad.error().describe(bad_json) << '\n';
  }

  // Direct file serialization / deserialization roundtrip
  std::error_code fs_ec{};
  const auto temp_dir = std::filesystem::temp_directory_path(fs_ec);
  if (!fs_ec) {
    const auto json_path = temp_dir / "iguana_basic_usage_config.json";
    auto file_roundtrip =
        iguana::to_file_json(cfg, json_path, {.pretty = true})
            .and_then([&json_path]() {
              return iguana::from_file_json<ServerConfig>(json_path);
            });
    std::filesystem::remove(json_path, fs_ec);
    if (!file_roundtrip) {
      std::cerr << file_roundtrip.error().describe() << '\n';
      return 1;
    }
    std::cout << "=== File JSON Roundtrip ===\nname=" << file_roundtrip->name
              << ", port=" << file_roundtrip->port << "\n\n";
  }

  // Human-readable debug string (zero external dependencies)
  std::cout << "=== String ===\n"
            << iguana::to_string(cfg) << "\n"
            << iguana::to_string(&acc) << "\n";
  return 0;
}
