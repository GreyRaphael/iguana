#include <chrono>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "iguana/pb/delimited.hpp"
#include "iguana/pb/wkt.hpp"

namespace {

namespace wkt = iguana::pb::wkt;

struct OrderEvent {
  int64_t order_id{};
  std::string symbol{};
  double price{};
  bool operator==(const OrderEvent&) const = default;
};

struct AuditRecord {
  wkt::timestamp created_at{};
  wkt::duration latency{};
  wkt::any payload{};
  wkt::field_mask updated_fields{};
  wkt::empty marker{};
  std::optional<wkt::int32_value> retry_count{};
  std::optional<wkt::string_value> trace_id{};
  bool operator==(const AuditRecord&) const = default;
};

[[nodiscard]] AuditRecord make_sample_record(int64_t order_id,
                                             std::string symbol,
                                             double price,
                                             int32_t retries) {
  using namespace std::chrono;
  const auto tp =
      sys_time<milliseconds>{milliseconds{1700000123456LL + order_id}};

  AuditRecord rec{};
  rec.created_at = wkt::timestamp::from_sys_time(tp);
  rec.latency = wkt::duration::from_chrono(microseconds{2500 + order_id});
  (void)rec.payload.pack(OrderEvent{order_id, std::move(symbol), price},
                         "demo.OrderEvent");
  rec.updated_fields = wkt::field_mask{{"price", "latency"}};
  rec.retry_count = wkt::int32_value{retries};
  rec.trace_id = wkt::string_value{"trace-" + std::to_string(order_id)};
  return rec;
}

[[nodiscard]] bool demo_wkt() {
  std::cout << "=== 1. Protobuf Well-Known Types (wkt) ===\n";

  const AuditRecord src = make_sample_record(1001, "IF2412", 4125.5, 0);
  if (!src.created_at.is_valid() || !src.latency.is_valid()) {
    std::cerr << "Invalid timestamp or duration\n";
    return false;
  }

  auto bin = iguana::to_pb(src);
  if (!bin) {
    std::cerr << "to_pb failed: " << bin.error().describe() << '\n';
    return false;
  }

  auto decoded = iguana::from_pb<AuditRecord>(*bin);
  if (!decoded || *decoded != src) {
    std::cerr << "AuditRecord round-trip failed\n";
    return false;
  }

  if (!decoded->payload.is_type("demo.OrderEvent")) {
    std::cerr << "Unexpected Any type_url: " << decoded->payload.type_url
              << '\n';
    return false;
  }

  auto event = decoded->payload.unpack<OrderEvent>();
  if (!event) {
    std::cerr << "Any unpack failed: " << event.error().describe() << '\n';
    return false;
  }

  const auto ms_tp =
      decoded->created_at.to_sys_time<std::chrono::milliseconds>();
  const auto us_dur =
      decoded->latency.to_chrono<std::chrono::microseconds>();

  std::cout << "timestamp_ms=" << ms_tp.time_since_epoch().count()
            << ", latency_us=" << us_dur.count()
            << ", any_type=" << decoded->payload.type_name()
            << ", order_id=" << event->order_id
            << ", symbol=" << event->symbol
            << ", retries=" << decoded->retry_count->value
            << " (explicit zero preserved)\n\n";
  return true;
}

[[nodiscard]] bool demo_delimited_buffer() {
  std::cout << "=== 2. Memory Length-Delimited Multi-Frame Buffer ===\n";

  const std::vector<AuditRecord> batch = {
      make_sample_record(2001, "IH2412", 2680.25, 0),
      make_sample_record(2002, "IC2412", 5890.75, 2),
  };

  std::string wire;
  for (const auto& rec : batch) {
    auto res = iguana::pb::to_pb_delimited(rec, wire);
    if (!res) {
      std::cerr << "to_pb_delimited failed: " << res.error().describe() << '\n';
      return false;
    }
  }
  std::cout << "Encoded " << batch.size() << " frames into " << wire.size()
            << " bytes\n";

  std::string_view cursor{wire};
  std::vector<AuditRecord> parsed;
  while (!cursor.empty()) {
    auto frame = iguana::pb::from_pb_delimited<AuditRecord>(cursor);
    if (!frame) {
      std::cerr << "from_pb_delimited failed: " << frame.error().describe()
                << '\n';
      return false;
    }
    parsed.push_back(std::move(*frame));
  }
  if (parsed != batch) {
    std::cerr << "Delimited buffer round-trip mismatch\n";
    return false;
  }
  std::cout << "Decoded " << parsed.size()
            << " frames cleanly, remaining_bytes=" << cursor.size() << '\n';

  // Simulate a partial TCP read where frame 1 is complete and frame 2 is cut off:
  // frame 1 decodes cleanly, while frame 2 returns truncated_data without
  // consuming its incomplete bytes.
  std::string_view tcp_buf = std::string_view{wire}.substr(0, wire.size() - 2);
  auto first_ok = iguana::pb::from_pb_delimited<AuditRecord>(tcp_buf);
  const size_t remaining_before_err = tcp_buf.size();
  auto second_partial = iguana::pb::from_pb_delimited<AuditRecord>(tcp_buf);
  if (!first_ok || second_partial ||
      second_partial.error().code != iguana::errc::truncated_data ||
      tcp_buf.size() != remaining_before_err) {
    std::cerr << "Expected truncated_data on truncated second frame\n";
    return false;
  }
  std::cout << "Half-frame check: frame1=ok, frame2=truncated_data, "
               "cursor_preserved="
            << (tcp_buf.size() == remaining_before_err ? "true" : "false")
            << "\n\n";
  return true;
}

[[nodiscard]] bool demo_delimited_stream() {
  std::cout << "=== 3. Stream Length-Delimited Frames & OOM Guard ===\n";

  const std::vector<OrderEvent> events = {
      {3001, "au2502", 612.4},
      {3002, "ag2502", 7845.0},
      {3003, "cu2501", 74320.0},
  };

  std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
  for (const auto& ev : events) {
    auto wres = iguana::pb::write_pb_delimited(ss, ev);
    if (!wres) {
      std::cerr << "write_pb_delimited failed: " << wres.error().describe()
                << '\n';
      return false;
    }
  }

  std::vector<OrderEvent> read_back;
  while (true) {
    OrderEvent item{};
    auto has_next = iguana::pb::read_pb_delimited(ss, item);
    if (!has_next) {
      std::cerr << "read_pb_delimited failed: " << has_next.error().describe()
                << '\n';
      return false;
    }
    if (!*has_next) {
      break;  // Clean EOF at frame boundary
    }
    read_back.push_back(std::move(item));
  }
  if (read_back != events) {
    std::cerr << "Stream round-trip mismatch\n";
    return false;
  }
  std::cout << "Streamed " << read_back.size() << " OrderEvent frames to EOF\n";

  // Guard against oversized frame length prefixes using max_message_size.
  std::stringstream oversized(std::ios::in | std::ios::out | std::ios::binary);
  if (!iguana::pb::write_pb_delimited(oversized, events.front())) {
    return false;
  }
  OrderEvent tmp{};
  auto limited = iguana::pb::read_pb_delimited(
      oversized, tmp, iguana::pb::read_options{.max_message_size = 8});
  if (limited || limited.error().code != iguana::errc::buffer_overflow) {
    std::cerr << "Expected buffer_overflow when frame exceeds max_message_size\n";
    return false;
  }
  std::cout << "Oversized frame guard: blocked with buffer_overflow\n";
  return true;
}

}  // namespace

int main() {
  if (!demo_wkt() || !demo_delimited_buffer() || !demo_delimited_stream()) {
    return 1;
  }
  return 0;
}
