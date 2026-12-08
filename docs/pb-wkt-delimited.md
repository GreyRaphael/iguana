# Protobuf Well-Known Types (WKT) 与 Length-Delimited 流式帧指南

`iguana::pb` 将 Well-Known Types 与 length-delimited 帧编解码作为独立的可选（opt-in）头文件提供，不引入额外运行时依赖，也兼容 `-fno-exceptions`：

```cpp
#include "iguana/pb/wkt.hpp"        // Well-Known Types (自动包含 iguana/pb.hpp)
#include "iguana/pb/delimited.hpp"  // Length-Delimited 流式帧 (自动包含 iguana/pb.hpp)
```

完整可运行代码见 [examples/pb_wkt_delimited.cpp](../examples/pb_wkt_delimited.cpp)。

---

## 一、Well-Known Types (`iguana/pb/wkt.hpp`)

命名空间为 `iguana::pb::wkt`，所有类型均通过非侵入式 `refl::meta_config` 按官方 `.proto` 字段编号定义，线格式与 `google.protobuf.*` 100% 兼容。

### 1. 类型与常用接口速查

| Protobuf 官方类型 | `iguana::pb::wkt` 类型 | 主要成员 / 便捷方法 |
| --- | --- | --- |
| `google.protobuf.Empty` | `wkt::empty` | 空消息占位 |
| `google.protobuf.Timestamp` | `wkt::timestamp` | `seconds`、`nanos`、`is_valid()`、`from_sys_time()`、`to_sys_time<Duration>()` |
| `google.protobuf.Duration` | `wkt::duration` | `seconds`、`nanos`、`is_valid()`、`from_chrono()`、`to_chrono<Duration>()` |
| `google.protobuf.Any` | `wkt::any` | `type_url`、`value`、`type_name()`、`is_type()`、`pack()`、`unpack<T>()` |
| `google.protobuf.FieldMask` | `wkt::field_mask` | `std::vector<std::string> paths` |
| `google.protobuf.*Value` | `wkt::double_value`、`wkt::float_value`、`wkt::int64_value`、`wkt::uint64_value`、`wkt::int32_value`、`wkt::uint32_value`、`wkt::bool_value`、`wkt::string_value`、`wkt::bytes_value` | 单个字段 `value`；配合 `std::optional<wkt::*>` 可区分「未设置」与「显式零值」 |

### 2. 快速上手示例

```cpp
#include <chrono>
#include <optional>
#include "iguana/pb/wkt.hpp"

namespace wkt = iguana::pb::wkt;

struct OrderEvent {
  int64_t order_id{};
  double price{};
};

struct AuditRecord {
  wkt::timestamp created_at{};
  wkt::duration latency{};
  wkt::any payload{};
  wkt::field_mask updated_fields{};
  std::optional<wkt::int32_value> retry_count{};  // 区别 nullopt 与 0
};

void example() {
  using namespace std::chrono;

  AuditRecord rec{};
  rec.created_at = wkt::timestamp::from_sys_time(system_clock::now());
  rec.latency = wkt::duration::from_chrono(microseconds{1500});
  (void)rec.payload.pack(OrderEvent{1001, 4125.5}, "demo.OrderEvent");
  rec.updated_fields = wkt::field_mask{{"price", "latency"}};
  rec.retry_count = wkt::int32_value{0};  // 显式序列化 tag + submessage(0)

  auto bin = iguana::to_pb(rec);
  auto back = iguana::from_pb<AuditRecord>(*bin);

  if (back && back->payload.is_type("demo.OrderEvent")) {
    auto ev = back->payload.unpack<OrderEvent>();
    auto dur_us = back->latency.to_chrono<microseconds>();
    (void)ev;
    (void)dur_us;
  }
}
```

> **提示**：`to_pb` 对 `wkt::timestamp`、`wkt::duration` 的线格式与官方完全一致；若调用 `iguana::pb::to_proto` 导出 `.proto`，当前会按结构体展开输出。

---

## 二、Length-Delimited 流式帧 (`iguana/pb/delimited.hpp`)

在网络粘包/分帧、日志落盘、WAL 或批量导出场景中，标准 Protobuf 消息本身不含总长度边界，习惯使用 `[varint 长度前缀][Protobuf 消息字节]` 格式连续拼接多个消息（兼容 Java `writeDelimitedTo` / `parseDelimitedFrom` 与官方 `SerializeDelimitedToZeroCopyStream` 约定）。

### 1. API 速查表

| 接口 | 签名要点 | 说明 |
| --- | --- | --- |
| `pb::to_pb_delimited` | `(val, std::string& out, opts)` / `(val, opts)` | 编码并**追加**一条 length-delimited 帧到 `std::string`（可循环连续追加） |
| `pb::from_pb_delimited` | `(val, std::string_view& in, opts)` / `<T>(std::string_view& in, opts)` | 从游标 `in` 消费一条帧并向前推进 `in`；成功时 `in` 指向下一帧，半包失败时不推进游标 |
| `pb::write_pb_delimited` | `(std::ostream& os, val, opts)` | 向文件/内存等输出流写入一条 length-delimited 帧 |
| `pb::read_pb_delimited` | `(std::istream& is, T& val, opts)` | 返回 `expected<bool, error>`：`true` 成功读到一帧；`false` 到达正常帧边界 EOF；其余错误见 `error` |

### 2. 内存多帧拼接与半包安全解包

```cpp
#include <string>
#include <string_view>
#include "iguana/pb/delimited.hpp"

// 连续写入多条消息到同一缓冲区
std::string wire;
(void)iguana::pb::to_pb_delimited(msg1, wire);
(void)iguana::pb::to_pb_delimited(msg2, wire);

// 循环解包：注意 cursor 为左值引用，每次成功会自动 remove_prefix
std::string_view cursor{wire};
while (!cursor.empty()) {
  auto msg = iguana::pb::from_pb_delimited<OrderEvent>(cursor);
  if (!msg) {
    if (msg.error().code == iguana::errc::truncated_data) {
      // 网络半包场景：cursor 未被消耗，等待更多字节拼接后再试
    }
    break;
  }
  // 使用 *msg ...
}
```

### 3. 文件/流连续读写与防 OOM 上限

```cpp
#include <fstream>
#include "iguana/pb/delimited.hpp"

// 写入文件流（例如 WAL 日志）
{
  std::ofstream ofs("events.pb.delim", std::ios::binary);
  (void)iguana::pb::write_pb_delimited(ofs, ev1);
  (void)iguana::pb::write_pb_delimited(ofs, ev2);
}

// 从文件流循环读取，直到 EOF
std::ifstream ifs("events.pb.delim", std::ios::binary);
iguana::pb::read_options ropts{.max_message_size = 16 * 1024 * 1024};  // 限制单帧上限 16 MiB
while (true) {
  OrderEvent ev{};
  auto has_next = iguana::pb::read_pb_delimited(ifs, ev, ropts);
  if (!has_next) {
    // 读取出错或单帧超过 max_message_size（返回 errc::buffer_overflow）
    break;
  }
  if (!*has_next) {
    // 正常到达文件末尾 (EOF)
    break;
  }
  // 使用 ev ...
}
```

> **安全机制**：`read_pb_delimited` 在读取帧头后先检查 `max_message_size`，且负载采用分块读取，遇到损坏的超大长度前缀会立即返回 `buffer_overflow` 或 `truncated_data`，不会一次性分配巨额内存导致 OOM。

---

## 三、构建并运行完整示例

```bash
cmake -B build -G Ninja
cmake --build build
./build/pb_wkt_delimited
```
