#include <iostream>
#include <map>
#include <optional>
#include <string>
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
  friend struct iguana::meta_config<Account>;
  int64_t id_{};
  std::string username_{};
  std::string secret_token_{"local_only"};
};

template <>
struct iguana::meta_config<Account> {
  static constexpr auto fields = std::make_tuple(
      iguana::field<&Account::id_>(iguana::alias<"user_id">, iguana::required,
                                   iguana::pb::tag<1>, iguana::pb::zigzag),
      iguana::field<&Account::username_>(iguana::required, iguana::pb::tag<2>),
      iguana::field<&Account::secret_token_>(iguana::skip));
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

  // YAML
  auto yaml_res = iguana::to_yaml(cfg);
  if (!yaml_res) {
    std::cerr << yaml_res.error().describe() << '\n';
    return 1;
  }
  std::cout << "=== YAML ===\n" << *yaml_res << "\n";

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
  return 0;
}
