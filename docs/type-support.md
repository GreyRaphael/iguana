# C++20+ 类型支持明细

本文档说明 `iguana`（以调试文本模块 `iguana/string.hpp` 及多格式序列化接口为准）对各类 C++20+ 类型的支持情况、输出/编解码行为、多格式差异以及受限类型的规避方案。

---

## 一、`iguana/string.hpp` 类型支持矩阵

### 1. 基础标量

| C++ 类型 | 支持情况 | 输出形式与说明 |
| --- | --- | --- |
| `bool` | ✅ 完整支持 | `true` / `false` |
| `char` | ✅ 完整支持 | 单引号字符（如 `'A'`），转义 `\n` / `\r` / `\t` / `\\` / `\'` 及控制字符 `\xHH` |
| `signed char` / `unsigned char` / `int8_t` / `uint8_t` ~ `int64_t` / `uint64_t` / `short` / `int` / `long` / `long long` / `size_t` | ✅ 完整支持 | 十进制整数（`int8_t`/`uint8_t` 按数值输出而非字符） |
| `float` / `double` / `long double` | ✅ 完整支持 | `std::to_chars` 优先，缺失浮点 `to_chars` 的老旧标准库或 `long double` 回退 `std::snprintf`；非有限值固定输出 `nan` / `inf` / `-inf` |
| `std::byte` | ✅ 完整支持 | 十六进制 `0xHH` |
| `std::nullptr_t` | ✅ 完整支持 | `nullptr` |
| `wchar_t` / `char16_t` / `char32_t` / `char8_t`（单个字符） | ⚠️ 基础支持 | 按无符号码点整数输出（如 `u'A'` -> `65`），不做 UTF-8 转码 |

### 2. 字符串与定长字符数组

| C++ 类型 | 支持情况 | 输出形式与说明 |
| --- | --- | --- |
| `std::string` / `std::string_view` | ✅ 完整支持 | 默认双引号包裹并转义控制字符（可通过 `quote_strings` / `escape_strings` 关闭）；UTF-8 多字节字符直接原样保留 |
| `const char*` / `char*` | ✅ 完整支持 | 空指针输出 `nullptr`，非空按 C 字符串输出 |
| `char[N]` | ✅ 完整支持 | 在 `N` 字节内按首个 `'\0'` 截断（兼容无 `'\0'` 结尾的 POD 缓冲区） |
| `std::u8string` / `std::u8string_view` / `const char8_t*` / `char8_t*` / `char8_t[N]` | ✅ 完整支持 | 按 UTF-8 字符串输出（空指针输出 `nullptr`，定长数组按首个 `'\0'` 截断） |
| `std::wstring` / `std::u16string` / `std::u32string` | ⚠️ 退化为数组 | 不在 `string_like` 范围内，会按序列容器输出码点数组（如 `[97, 98]`） |
| `std::wstring_view` / `std::u16string_view` / `std::u32string_view` / `const wchar_t*` 等 | ❌ 未特化 | 宽 `string_view` 走 `<TypeName>` 兜底；宽 C 指针按对象指针输出 `0x...` |

### 3. 枚举类型

| C++ 类型 | 支持情况 | 输出形式与说明 |
| --- | --- | --- |
| 有作用域枚举 `enum class` | ✅ 完整支持 | 命中反射名直接输出枚举名；未命中底层值回退为 `EnumType(value)`；`write_enum_as_string = false` 时统一输出 `EnumType(value)` |
| 旧式无作用域 `enum`（含负值与固定底层类型） | ✅ 完整支持 | 同上（由 `refl::enum_to_name` 原生支持）；若需要越界数值或兼容 Clang 20+，建议指定固定底层类型（如 `enum Code : int`）或特化 `refl::enum_config<E>` |

### 4. 指针类型

| C++ 类型 | 支持情况 | 输出形式与说明 |
| --- | --- | --- |
| 顶层调用 `iguana::to_string(T*)` / `to_string(const T*)`（`T` 可反射） | ✅ 完整支持 | 空指针返回 `"nullptr"`，非空解引用输出 `Type[size=N](...)` |
| 结构体内的对象指针（`T*` / `const T*` / `volatile T*` / `void*`） | ✅ 完整支持 | 空指针输出 `nullptr`，非空输出 `0x...` 地址（不自动解引用，避免自引用结构体死循环） |
| 函数指针（如 `void (*)(int)`） | ✅ 安全输出 | 空指针输出 `nullptr`，非空输出 `<类型签名>`（不触发非法的 `void*` 强转） |
| 成员指针（如 `int T::*`） | ⚠️ 兜底输出 | 按 `<TypeName>` 兜底 |

### 5. 包装类型与容器

| C++ 类型 | 支持情况 | 输出形式与说明 |
| --- | --- | --- |
| `std::optional<T>` / `std::unique_ptr<T>` / `std::shared_ptr<T>` | ✅ 完整支持 | 空值输出 `null`，非空递归格式化 `*val` |
| `std::variant<Ts...>` | ✅ 完整支持 | 按当前活跃分支格式化（`valueless_by_exception` 输出 `<valueless>`） |
| `std::pair<A, B>` / `std::tuple<Ts...>` | ✅ 完整支持 | `(a, b)` / `(e0, e1, ...)` |
| `std::vector` / `std::deque` / `std::list` / `std::set` / `std::unordered_set` / `std::multiset` | ✅ 完整支持 | `[e0, e1, ...]`，支持 `max_elements` 截断并附带 `... (+M more)` |
| `std::map` / `std::unordered_map` / `std::multimap` | ✅ 完整支持 | `{k: v, ...}`，支持 `max_elements` 截断与 `pretty` 多行缩进 |
| `std::array<T, N>` / `std::span<T>` / C 数组 `T[N]` | ✅ 完整支持 | `[e0, e1, ...]`（`char[N]`、`char8_t[N]` 与 `std::byte` 范围另有专用处理） |
| `std::vector<std::byte>` / `std::array<std::byte, N>` / `std::span<const std::byte>` / `std::byte[N]` / 标记了 `iguana::binary` 的 `std::string` 或 `std::string_view` | ✅ 完整支持 | 输出 `<bin:N bytes hex...>`（空负载输出 `<bin:0 bytes>`，超过 `max_binary_bytes` 截断为 `...`） |

### 6. 结构体与嵌套深度

| C++ 类型 | 支持情况 | 输出形式与说明 |
| --- | --- | --- |
| 聚合体结构体（默认最多 128 字段，可通过 `refl/scripts/gen_bind.py` 扩展） | ✅ 完整支持 | 根结构体默认输出 `Name[size=N](...)`（可配 `show_size` / `show_nested_size`），支持嵌套递归与 `max_depth` 保护（超出输出 `<max_depth>`） |
| 非聚合体 / 自定义别名 / 跳过字段（`refl::meta_config<T>`） | ✅ 完整支持 | 支持 `refl::alias`、`refl::skip`、`meta_config<T>::name` 与 `iguana::binary` |
| 侵入式私有成员反射（`refl::reflect_access`） | ✅ 完整支持 | 通过类内 `refl_fields()` / `refl_name()` 反射私有成员 |

---

## 二、多格式行为差异对比

| 维度 | `json` | `json5` | `yaml` | `toml` | `ini` | `pb` | `msgpack` / `cbor` | `string` |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `NaN` / `Inf` | 默认报错；`allow_nan_inf_as_null=true` 时写 `null` | `allow_nan_inf=true`（默认）写 `NaN` / `Infinity` | 写 `.nan` / `.inf` / `-.inf` | 写 `nan` / `inf` / `-inf` | 写 `nan` / `inf` / `-inf` | IEEE-754 原始字节 | IEEE-754 原始字节 | 写 `nan` / `inf` / `-inf` |
| 枚举输出 | 字符串名或底层整数 | 字符串名或底层整数 | 字符串名或底层整数 | 字符串名或底层整数 | 字符串名或底层整数 | 始终为 varint 整数 | 字符串名或底层整数 | 枚举名，未命中回退 `Enum(val)` |
| 空值 / `optional` | 写 `null` | 写 `null` | 写 `null` | 字段省略键；数组内空值报 `unsupported_type` | 字段默认省略键（可配 `key =`）；`key = ""` 保留空串 | 未出现字段保留默认 | 写 `nil` / `null` | 输出 `null` 或解引用值 |
| 原生日期时间 | 需 `custom_codec` | 需 `custom_codec` | 需 `custom_codec` | 原生 `iguana::toml::{date,time,local_datetime,offset_datetime}` | 需 `custom_codec` | 需 `custom_codec` | 需 `custom_codec` | 可反射输出或 `custom_codec` |
| 二进制负载（`std::byte` 范围 / `iguana::binary`） | `std::byte` 需先转码或用 `custom_codec` | 同左 | 同左 | 同左 | 同左 | 编码为 proto `bytes`（`iguana::binary` 与 `pb::bytes` 等价） | 编码为 `bin` / Major Type 2 | 输出 `<bin:N bytes ...>` 十六进制预览 |
| 未支持类型处理 | 编译期 `static_assert` 报错 | 编译期 `static_assert` 报错 | 编译期 `static_assert` 报错 | 编译期 `static_assert` 报错（数组内空值及非表根等报错） | 编译期 `static_assert` 报错（二维嵌套数组等报 `unsupported_type`） | 编译期 `static_assert` 报错 | 编译期 `static_assert` 报错 | 安全回退为 `<TypeName>` |

---

## 三、当前不受支持或受限的类型与规避方案

1. **位域（bitfield）与匿名联合体（anonymous union）成员**：受限于 C++20 结构化绑定语言规则，包含此类成员的结构体不能直接进行零宏聚合体自动反射。请使用 `refl::meta_config<T>` 显式描述支持的字段，或通过 `refl::is_reflect_excluded_v<T> = true` 排除自动反射。
2. **GNU 扩展 128 位整数（`__int128` / `unsigned __int128`）与 C++23 `<stdfloat>`**：在严格 `-std=c++20` 下不满足 `std::integral` / `std::floating_point`；`string` 模块会安全输出 `<TypeName>`，其余严格协议模块会触发编译期 `static_assert`。
3. **非序列推送容器与弱引用/杂项标准类型**：`std::forward_list`（无 `push_back`）、`std::weak_ptr`、`std::bitset`、`std::chrono::duration`、`std::filesystem::path`、函数指针/成员指针等无法在严格协议中直接往返编解码；在 `iguana/string.hpp` 中，函数指针/成员指针及上述类型会安全输出或以 `<TypeName>` 兜底。

---

## 四、使用 `iguana::custom_codec` 自定义类型格式

对于任何受限类型或需要定制打印格式的类型，只需特化 `iguana::custom_codec<T, iguana::string::format>`（无需修改库源码）：

```cpp
#include <chrono>
#include "iguana/string.hpp"

template <>
struct iguana::custom_codec<std::chrono::milliseconds, iguana::string::format> {
  [[nodiscard]] static iguana::expected<void, iguana::error> write(
      const std::chrono::milliseconds& d, iguana::codec::string_sink& sink,
      const iguana::string::write_options&) {
    auto s = std::to_string(d.count());
    sink.append(s);
    sink.append("ms");
    return {};
  }
};
```

---

## 五、Protobuf (proto3) 扩展能力与规范约束

1. **严格模式选项与上限保护**：`pb::write_options` / `pb::read_options` 支持 `validate_utf8 = true`（默认 `false` 兼容旧二进制字符串用法；标记 `pb::bytes` 或 `iguana::binary` 的字段豁免 UTF-8 校验），`pb::read_options::max_message_size` 默认为 2 GiB（`max_pb_message_size`）。
2. **容器与 Map 键规则**：完整支持 `std::set` / `std::unordered_set` / 非字节 `std::array<T, N>`（标量 packed 写出，兼容 unpacked 读取）；`map` 键遵循 proto3 规范，仅允许整数（含 `pb::sint*` / `pb::fixed*`）、`bool` 与字符串类型（浮点、枚举、`bytes` 与结构体键在编译期拒绝）。
3. **`pb::to_proto` 单根与多根递归导出**：默认 `recursive = true`，同时支持 `pb::to_proto<T>(name, opts)`、`pb::to_proto<T>(opts)` 与多根重载 `pb::to_proto<T1, T2, ...>(opts)`（及无参默认重载），多个根消息共享去重表并递归导出嵌套 `message`、枚举（支持 `refl::enum_config` 别名自动生成 `option allow_alias = true;`）与 `package`（通过 `pb::proto_options` 配置）；完整协议导出示例见 [examples/export_proto.cpp](../examples/export_proto.cpp)（将 [examples/protocols.h](../examples/protocols.h) 导出为 `examples/protocols.proto`）。
4. **`custom_codec<T, iguana::pb::format>` 自定义扩展**：支持自定义 `wire` 类型（默认 `wire_type::length_delimited`，可选 `varint`/`fixed32`/`fixed64`）、可选 `is_default(v)` 零值省略以及 `proto_type_name` 导出名。
5. **可选独立扩展头文件（opt-in）**：完整用法与示例见 [docs/pb-wkt-delimited.md](pb-wkt-delimited.md) 与 [examples/pb_wkt_delimited.cpp](../examples/pb_wkt_delimited.cpp)：
   - `iguana/pb/wkt.hpp`：提供 `iguana::pb::wkt` 命名空间下的 `empty`、`timestamp`、`duration`、`any`、`field_mask` 与 9 种 `*Value` 包装类型（含 `std::chrono` 互转、`is_valid()` 校验与 `any::pack`/`unpack`）。
   - `iguana/pb/delimited.hpp`：提供无异常、防超大帧头 OOM 的长度前缀帧接口 `to_pb_delimited` / `from_pb_delimited` 与 `std::istream`/`std::ostream` 流式帧接口 `write_pb_delimited` / `read_pb_delimited`。
