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

### 1. 适用场景与对比普通做法的优势

**主要场景**：跨语言 / 跨团队开放 API 对接、微服务 / gRPC 互通、事件总线透传、审计日志记录，以及局部字段更新（PATCH）。

| 对比维度 | 普通自定义字段做法 | 使用 WKT 的优点 |
| --- | --- | --- |
| **时间戳 / 时长** | `int64 timestamp`（单位靠文档或口头约定：秒 / 毫秒 / 纳秒） | 统一 `seconds + nanos` 纳秒精度，与各语言标准库（C++ `std::chrono`、Go `time.Time`、Java `Instant` 等）天然互通、无单位歧义 |
| **多态动态载体** | `oneof`（每新增类型都需修改外层结构）或裸 `bytes`（缺少类型标识） | `wkt::any` 自带 `type_url`，网关与中间件无需依赖全部业务类型即可透传，消费端按 `is_type()` 精确 `unpack<T>()` |
| **局部字段更新** | 全量覆盖或额外维护一组 `bool has_xxx` 标志位 | `wkt::field_mask` 直接声明变更字段路径列表，避免 proto3 默认零值误覆盖未修改字段 |
| **可空标量语义** | 标量默认省略零值，旧版客户端生态可能不支持 proto3 `optional` | `std::optional<wkt::*Value>` 兼容全版本 proto3/gRPC 生态，严格区分「未设置」与「显式零值」 |

> **选型取舍**：在内部超低延迟热路径（如撮合引擎内部通信）中，直接约定单位的 `int64_t` 与静态 `oneof` 更紧凑高效；WKT 更适合**对外契约标准化、跨语言互通与动态解耦**场景。

### 2. 类型与常用接口速查

| Protobuf 官方类型 | `iguana::pb::wkt` 类型 | 主要成员 / 便捷方法 |
| --- | --- | --- |
| `google.protobuf.Empty` | `wkt::empty` | 空消息占位 |
| `google.protobuf.Timestamp` | `wkt::timestamp` | `seconds`、`nanos`、`is_valid()`、`from_sys_time()`、`to_sys_time<Duration>()` |
| `google.protobuf.Duration` | `wkt::duration` | `seconds`、`nanos`、`is_valid()`、`from_chrono()`、`to_chrono<Duration>()` |
| `google.protobuf.Any` | `wkt::any` | `type_url`、`value`、`type_name()`、`is_type()`、`pack()`、`unpack<T>()` |
| `google.protobuf.FieldMask` | `wkt::field_mask` | `std::vector<std::string> paths` |
| `google.protobuf.*Value` | `wkt::double_value`、`wkt::float_value`、`wkt::int64_value`、`wkt::uint64_value`、`wkt::int32_value`、`wkt::uint32_value`、`wkt::bool_value`、`wkt::string_value`、`wkt::bytes_value` | 单个字段 `value`；配合 `std::optional<wkt::*>` 可区分「未设置」与「显式零值」 |

### 3. 快速上手示例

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

### 1. 为什么需要、典型场景与对比优势

标准 Protobuf 二进制编码本身**不包含消息结束边界**——如果直接把多条普通 `to_pb` 的输出拼接进同一连接或文件再用 `from_pb` 解析，Protobuf 会将其**合并视作同一条消息**（后条同名字段覆盖前条）。`length-delimited` 在每条消息前写入变长 varint 长度前缀（`[varint 长度][Protobuf 消息字节]`），明确划定帧边界，并与 Java `writeDelimitedTo` / `parseDelimitedFrom` 及官方 C++ delimited API 完全互通。

**主要场景**：
- **TCP / Unix Socket 长连接通信**：连续收发请求与推送，优雅处理**粘包**与**半包**。
- **WAL / 订单日志 / 行情回放**：将海量消息顺序追加写入单个二进制文件，事后逐条流式回放。
- **批量数据导入导出与进程间管道通信**。

**对比普通方案的优势**：
- **对比外层包裹 `repeated` 大消息**：内存占用 **O(1)**，无需把海量对象全量攒在内存中编解码，支持边产生边落盘与异常崩溃后已写入前缀帧的完整恢复。
- **对比手写固定 4 字节长度头**：对 `< 128` 字节小消息 varint 帧头只需 **1 字节**（节省 75% 帧头空间）；内置生态标准格式、半包不破游标（`from_pb_delimited` 返回 `truncated_data` 并保持游标原地不动）、以及 `read_pb_delimited` 的 `max_message_size` 防超大帧头 OOM 与分块读取保护。

### 2. Varint（Base-128）长度头规则与网络流式定界原理

`delimited` 并非“没有长度头”，而是采用**自定界的 Varint 变长长度头（1~10 字节）**替代固定 4 字节头，因此接收端无需提前约定长度头占几字节即可从字节流中准确切包：

1. **比特位布局（`1 + 7` 编码）**：每个字节的最高位（bit 7，`0x80`）为**延续位**——`1` 表示后续还有字节属于该长度，`0` 表示这是长度头的**最后一字节**；低 7 位（bit 6..0，`0x7F`）按**小端序**（低 7 位在前，每字节权值递增 $2^7$）存放实际长度。
   - **例 1（长度 `50`）**：`50 < 128`，仅需 1 字节：`0x32`（最高位为 `0`，立即可知长度头结束，后续读 50 字节负载）。
   - **例 2（长度 `300`）**：二进制 `1_0010_1100` 按 7 位切片为低组 `0101100`（`0x2C`）和高组 `0000010`（`0x02`）；第 1 字节最高位置 `1` 得 `0xAC`，第 2 字节最高位置 `0` 得 `0x02`，拼得 `0xAC 0x02`。
2. **长度范围与字节开销**：
   - `0 ~ 127`：**1 字节**；`128 ~ 16,383`：**2 字节**；`16,384 ~ 2,097,151`：**3 字节**；64 位整数最多 **10 字节**。
3. **在 TCP 字节流中的拆包原理**：
   - **长度头半包**：只收到 `0xAC`（bit 7 = `1`）时，解码器立刻知道长度头未收齐 → 返回 `errc::truncated_data` 并保留未消费游标，等待后续字节；
   - **消息体半包**：读到 bit 7 = `0` 的字节算出 `len` 后，若剩余缓冲区不足 `len` 字节 → 返回 `errc::truncated_data` 且游标不前进；
   - **多包粘包**：剩余字节 `>= len` 时精准切出 `len` 字节交给 `from_pb` 解析，第 `len + 1` 字节天然是下一帧的 Varint 长度头；
   - **畸形死循环防护**：若连续 10 字节 bit 7 仍未清零（或溢出 64 位），立即返回 `errc::varint_overflow`。

> **与网络库固定 4 字节头配合建议**：如果现有网络库已统一使用定长 4 字节长度头（如 `LengthFieldBasedFrameDecoder`）拆出完整 payload，业务层直接调用普通 `iguana::to_pb` / `iguana::from_pb` 即可，**无需再嵌套 `delimited` 造成双层长度头**；`delimited` 适用于无网络拆包层的本地 WAL/回放文件、管道传输，或需要与官方 Protobuf/gRPC/Netty `ProtobufVarint32FrameDecoder` 等生态互操作的场景。

### 3. API 速查表

| 接口 | 签名要点 | 说明 |
| --- | --- | --- |
| `pb::to_pb_delimited` | `(val, std::string& out, opts)` / `(val, opts)` | 编码并**追加**一条 length-delimited 帧到 `std::string`（可循环连续追加） |
| `pb::from_pb_delimited` | `(val, std::string_view& in, opts)` / `<T>(std::string_view& in, opts)` | 从游标 `in` 消费一条帧并向前推进 `in`；成功时 `in` 指向下一帧，半包失败时不推进游标 |
| `pb::write_pb_delimited` | `(std::ostream& os, val, opts)` | 向文件/内存等输出流写入一条 length-delimited 帧 |
| `pb::read_pb_delimited` | `(std::istream& is, T& val, opts)` | 返回 `expected<bool, error>`：`true` 成功读到一帧；`false` 到达正常帧边界 EOF；其余错误见 `error` |

### 4. 内存多帧拼接与半包安全解包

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

### 5. 文件/流连续读写与防 OOM 上限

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
