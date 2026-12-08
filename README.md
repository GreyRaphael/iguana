# iguana (C++20+ Header-Only)

纯 C++20+、零第三方运行时依赖的 Header-Only 编译期反射与多格式序列化库，原生跨平台支持 **Linux / Windows / macOS**，当前支持 **JSON**、**JSON5**、**YAML**、**TOML (v1.0.0)**、**INI**、**Protobuf (proto3 binary wire)**、**MessagePack** 与 **CBOR (RFC 8949)**。

## 核心特性

- **纯 C++20+ Header-Only & 零第三方运行时依赖**：基于标准库与独立的 C++20+ 反射库 [`refl`](https://github.com/GreyRaphael/refl)（Git Submodule），不依赖 `frozen`、`fast_float`、`dragonbox` 等外部库。
- **零宏无侵入反射 & 统一 IR**：
  - 聚合体结构体开箱即用，无需任何宏或模板注册。
  - 非聚合体、字段别名（`refl::alias`）、跳过字段（`refl::skip`）、必填校验（`refl::required`）、二进制字节流标记（`iguana::binary`）、Protobuf 标签与编码策略均通过非侵入式 `refl::meta_config<T>` 声明。
  - 通过 `refl::reflect_access`（无宏私有成员反射）与 `refl::detail::backend_cxx26`（C++26 `<meta>` P2996）平滑扩展。
- **零未定义行为（Zero-UB）**：
  - 彻底移除 STL 私有成员 Hack、字节偏移指针算术强转以及未对齐 `reinterpret_cast`。
  - 查找表使用纯 `consteval` 自研 `static_string_map` / `static_int_map`，分派采用编译期函数指针表。
- **无异常核心与 C++23 风格 `expected`**：
  - 全部 `to_*` / `from_*` 与 `serialize` / `deserialize` 返回 `iguana::expected<T, iguana::error>`（含 `and_then`、`transform`、`or_else`、`transform_error`），错误信息精确到 `offset` 并支持按需生成 `line:col` 诊断。
- **二进制字节与零拷贝视图统一约定**：
  - `std::vector<uint8_t>` 保持跨格式整数数组语义；`std::vector<std::byte>`、`std::span<const std::byte>`、`std::array<std::byte, N>` 及附加 `iguana::binary` 属性的 `std::string` / `std::string_view` 映射为 MessagePack `bin` 与 CBOR Major Type 2。
- **面向未来的 Codec 抽象**：
  - 通过 `iguana::codec::codec_traits<Format>`、`custom_codec<T, Format>`、`text_cursor`/`binary_cursor`、`string_sink`/`byte_sink` 抽象，轻松扩展更多自定义协议。

## 编译器基线

- **Linux**: GCC 11+ / Clang 15+
- **macOS**: Apple Clang 15+（macOS SDK 支持完整 `<charconv>` 浮点转换）
- **Windows**: MSVC 2022 17.8+（CMake INTERFACE target 自动附加 `/Zc:__cplusplus /utf-8 /bigobj`）

## 快速上手

```cpp
#include "iguana/iguana.hpp"

struct Config {
  std::string name;
  uint16_t port;
  bool tls;
};

int main() {
  Config cfg{"api", 8443, true};

  auto json_str = iguana::to_json(cfg, {.pretty = true});
  auto json5_str = iguana::to_json5(cfg, {.pretty = true});
  auto yaml_str = iguana::to_yaml(cfg);
  auto toml_str = iguana::to_toml(cfg);
  auto ini_str = iguana::to_ini(cfg);
  auto pb_bytes = iguana::to_pb(cfg);
  auto mp_bytes = iguana::to_msgpack(cfg, {.struct_as_array = true});
  auto cbor_bytes = iguana::to_cbor(cfg, {.deterministic = true});
  auto dbg_str = iguana::to_string(cfg);

  auto back = iguana::from_json<Config>(*json_str);
  // 直接读写文件（原生支持 std::filesystem::path / 字符串路径）：
  auto file_cfg =
      iguana::to_file_json(cfg, "config.json", {.pretty = true})
          .and_then([]() { return iguana::from_file_json<Config>("config.json"); });

  // 或者使用协议无关泛型接口与 monadic 链式调用：
  auto res = iguana::serialize<iguana::pb::format>(cfg)
                 .and_then([](const std::string& bin) {
                   return iguana::deserialize<iguana::pb::format, Config>(bin);
                 });
  // 协议无关文件往返：
  auto pb_file =
      iguana::to_file<iguana::pb::format>(cfg, "config.pb")
          .and_then([]() {
            return iguana::from_file<iguana::pb::format, Config>("config.pb");
          });
}
```

## 支持格式与测试套件

| 格式 | 头文件 | 命名空间 | 单元测试 |
| --- | --- | --- | --- |
| JSON | `iguana/json.hpp` | `iguana::json` | `test_json` |
| JSON5 | `iguana/json5.hpp` | `iguana::json5` | `test_json5` |
| YAML | `iguana/yaml.hpp` | `iguana::yaml` | `test_yaml` |
| TOML (v1.0.0) | `iguana/toml.hpp` | `iguana::toml` | `test_toml` |
| INI | `iguana/ini.hpp` | `iguana::ini` | `test_ini` |
| Protobuf | `iguana/pb.hpp` | `iguana::pb` | `test_pb`、`test_pb_ext` |
| MessagePack | `iguana/msgpack.hpp` | `iguana::msgpack` | `test_msgpack` |
| CBOR (RFC 8949) | `iguana/cbor.hpp` | `iguana::cbor` | `test_cbor` |
| String | `iguana/string.hpp` | `iguana::string` | `test_string` |

基础、反射与文件测试：`test_core`、`test_reflect`、`test_file`；Protobuf 支持单/多根递归去重导出（`iguana::pb::to_proto<T1, T2, ...>()`），可选扩展头文件见 `iguana/pb/wkt.hpp`（Well-Known Types）与 `iguana/pb/delimited.hpp`（length-delimited 流式帧），快速上手说明见 [docs/pb-wkt-delimited.md](docs/pb-wkt-delimited.md)。

### 文件直接读写接口（C++20）

所有双向格式均提供 `iguana::to_file_{format}` 与 `iguana::from_file_{format}`（`json` / `json5` / `yaml` / `toml` / `ini` / `pb` / `msgpack` / `cbor`），`iguana::string` 提供只写调试接口 `iguana::to_file_string`，同时提供协议无关泛型接口 `iguana::to_file<Format>` 与 `iguana::from_file<Format>`：

- **统一路径参数**：接受 `const std::filesystem::path&`（兼容 C 字符串、`std::string`、`std::string_view`、`std::u8string`、`std::filesystem::path`）。
- **编译期安全约束**：`from_file_*` 要求目标类型为拥有所有权的类型，通过 C++20 Concept 在编译期拦截顶层 `std::string_view` / `std::span<const std::byte>`，避免悬垂视图。
- **不破坏已有文件**：`to_file_*` 会先在内存中完成序列化，成功后再以二进制模式打开并截断目标文件写入；底层统一使用无异常 `std::error_code` 重载（兼容 `-fno-exceptions`）。

各格式及 `iguana/string.hpp` 的详细 C++20+ 类型支持矩阵、边界情况与 `custom_codec` 扩展说明见 [docs/type-support.md](docs/type-support.md)。

## 构建与测试

```bash
git clone --recursive https://github.com/GreyRaphael/iguana.git
cd iguana
cmake -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
./build/basic_usage
./build/export_proto
./build/pb_wkt_delimited
```

开启 AddressSanitizer 与 UndefinedBehaviorSanitizer：

```bash
cmake -B build-asan -G Ninja -DIGUANA_ENABLE_SANITIZERS=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```

开启多协议性能基准测试：

```bash
cmake -B build-bench -DCMAKE_BUILD_TYPE=Release -DIGUANA_BUILD_BENCHMARKS=ON
cmake --build build-bench -j
./build-bench/bench_all
```

## CMake 集成

方式一 — `add_subdirectory` / Git Submodule：

```cmake
add_subdirectory(third_party/iguana)
target_link_libraries(your_app PRIVATE iguana::iguana)
```

方式二 — `FetchContent`：

```cmake
include(FetchContent)
FetchContent_Declare(
  iguana
  GIT_REPOSITORY https://github.com/GreyRaphael/iguana.git
  GIT_TAG v1.5.0
)
FetchContent_MakeAvailable(iguana)
target_link_libraries(your_app PRIVATE iguana::iguana)
```

作为子项目引入时，`IGUANA_BUILD_TESTS` 与 `IGUANA_BUILD_EXAMPLES` 自动默认为 `OFF`；也可以直接从 [GitHub Releases](https://github.com/GreyRaphael/iguana/releases) 下载 `iguana-v1.5.0-headers.tar.gz` / `.zip`（解压即得 `third_party/iguana/`、`third_party/refl/` 与 `README.md`），将 `third_party` 加入头文件搜索路径（`-Ithird_party`）零 CMake 引入 `#include "iguana/iguana.hpp"`。
