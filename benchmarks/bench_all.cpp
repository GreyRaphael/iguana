#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "iguana/iguana.hpp"

#if defined(__has_feature)
#  if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#    define IGUANA_BENCH_NO_NEW_OVERRIDE 1
#  endif
#endif
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#  define IGUANA_BENCH_NO_NEW_OVERRIDE 1
#endif

static std::atomic<size_t> g_alloc_count{0};
static thread_local bool g_track_allocs = false;

#ifndef IGUANA_BENCH_NO_NEW_OVERRIDE
#if defined(__GNUC__) && !defined(__clang__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void* operator new(std::size_t sz) {
  if (g_track_allocs) {
    g_alloc_count.fetch_add(1, std::memory_order_relaxed);
  }
  void* p = std::malloc(sz ? sz : 1);
  if (!p) {
    throw std::bad_alloc();
  }
  return p;
}

void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
#if defined(__GNUC__) && !defined(__clang__)
#  pragma GCC diagnostic pop
#endif
#endif

namespace bench_data {

struct Order {
  int32_t id = 0;
  double price = 0.0;
  int64_t volume = 0;
  bool operator==(const Order&) const = default;
};

struct OrderNoFloat {
  int32_t id = 0;
  int64_t price_ticks = 0;
  int64_t volume = 0;
  bool operator==(const OrderNoFloat&) const = default;
};

struct Trade {
  int32_t order_id = 0;
  int32_t trade_id = 0;
  double price = 0.0;
  int64_t volume = 0;
  bool operator==(const Trade&) const = default;
};

struct Login {
  std::string name;
  std::string password;
  bool operator==(const Login&) const = default;
};

struct LoginResponse {
  int32_t error_code = 0;
  std::string error_message;
  bool operator==(const LoginResponse&) const = default;
};

struct Request {
  std::variant<Login, Order> message_type;
  bool operator==(const Request&) const = default;
};

struct Response {
  std::variant<LoginResponse, Trade> message_type;
  bool operator==(const Response&) const = default;
};

struct MarketTick {
  int64_t ts = 0;
  int32_t seq = 0;
  std::string symbol{};
  double bid1 = 0.0;
  double ask1 = 0.0;
  int64_t bid_vol = 0;
  int64_t ask_vol = 0;
  std::vector<int32_t> levels{};
  std::vector<double> prices{};
  bool operator==(const MarketTick&) const = default;
};

inline MarketTick make_market_tick() {
  MarketTick t{};
  t.ts = 1700000000123456LL;
  t.seq = 420001;
  t.symbol = "BTC-USDT";
  t.bid1 = 68123.5;
  t.ask1 = 68124.0;
  t.bid_vol = 12345;
  t.ask_vol = 67890;
  t.levels = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  t.prices = {100.25, 100.5, 100.75, 101.0, 101.25, 101.5, 101.75, 102.0};
  return t;
}

}  // namespace bench_data

#if defined(__GNUC__) || defined(__clang__)
static inline void do_not_optimize(const void* p) noexcept {
  __asm__ __volatile__("" : : "g"(p) : "memory");
}
#else
static volatile const void* g_sink = nullptr;
static inline void do_not_optimize(const void* p) noexcept { g_sink = p; }
#endif

template <typename T, typename WriteFn, typename ReadFn>
void run_bench(const char* name, const T& sample, WriteFn write_fn,
               ReadFn read_fn, int iters, int warmup = 20000) {
  std::string buf;
  buf.reserve(4096);

  buf.clear();
  auto wr = write_fn(sample, buf);
  if (!wr) {
    std::printf("[FAIL] write %s: %s\n", name, wr.error().describe().c_str());
    std::exit(1);
  }
  const std::string wire = buf;

  T check{};
  auto rr = read_fn(check, wire);
  if (!rr || !(check == sample)) {
    std::printf("[FAIL] roundtrip %s\n", name);
    std::exit(1);
  }

  for (int i = 0; i < warmup; ++i) {
    buf.clear();
    auto w = write_fn(sample, buf);
    T tmp{};
    auto r = read_fn(tmp, wire);
    do_not_optimize(&w);
    do_not_optimize(&r);
    do_not_optimize(buf.data());
    do_not_optimize(&tmp);
  }

  // Count allocations (1000 ops each)
  g_alloc_count.store(0, std::memory_order_relaxed);
  g_track_allocs = true;
  for (int i = 0; i < 1000; ++i) {
    buf.clear();
    auto w = write_fn(sample, buf);
    do_not_optimize(&w);
    do_not_optimize(buf.data());
  }
  g_track_allocs = false;
  const double write_allocs =
      static_cast<double>(g_alloc_count.load(std::memory_order_relaxed)) /
      1000.0;

  g_alloc_count.store(0, std::memory_order_relaxed);
  g_track_allocs = true;
  for (int i = 0; i < 1000; ++i) {
    T tmp{};
    auto r = read_fn(tmp, wire);
    do_not_optimize(&r);
    do_not_optimize(&tmp);
  }
  g_track_allocs = false;
  const double read_allocs =
      static_cast<double>(g_alloc_count.load(std::memory_order_relaxed)) /
      1000.0;

  // Time write
  const auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < iters; ++i) {
    buf.clear();
    auto w = write_fn(sample, buf);
    do_not_optimize(&w);
    do_not_optimize(buf.data());
  }
  const auto t1 = std::chrono::steady_clock::now();

  // Time read
  for (int i = 0; i < iters; ++i) {
    T tmp{};
    auto r = read_fn(tmp, wire);
    do_not_optimize(&r);
    do_not_optimize(&tmp);
  }
  const auto t2 = std::chrono::steady_clock::now();

  const double write_ns =
      std::chrono::duration<double, std::nano>(t1 - t0).count() / iters;
  const double read_ns =
      std::chrono::duration<double, std::nano>(t2 - t1).count() / iters;
  const double write_mbs =
      (static_cast<double>(wire.size()) * 1000.0) / (write_ns * 1.048576);
  const double read_mbs =
      (static_cast<double>(wire.size()) * 1000.0) / (read_ns * 1.048576);

  std::printf(
      "%-28s | %4zuB | write=%7.2f ns (%7.1f MB/s, %3.1f alloc) | "
      "read=%7.2f ns (%7.1f MB/s, %3.1f alloc)\n",
      name, wire.size(), write_ns, write_mbs, write_allocs, read_ns, read_mbs,
      read_allocs);
}

int main() {
  using namespace bench_data;

  const Request req_login{Login{"gewei", "123456"}};
  const Response rsp_login{LoginResponse{-1, "failure"}};
  const Request req_order{Order{123456, 99.95, 100000}};
  const Response rsp_trade{Trade{123456, 789012, 99.95, 100000}};
  const Order ord{123456, 99.95, 100000};
  const OrderNoFloat ord_nf{123456, 9995, 100000};
  const MarketTick tick = make_market_tick();

  constexpr int kFastIters = 1000000;
  constexpr int kMedIters = 500000;
  constexpr int kSlowIters = 200000;

  std::printf("=== Protobuf ===\n");
  auto pb_w = [](const auto& v, std::string& out) {
    return iguana::to_pb(v, out);
  };
  auto pb_r = [](auto& v, std::string_view in) {
    return iguana::from_pb(v, in);
  };
  run_bench("PB Request(Login)", req_login, pb_w, pb_r, kFastIters);
  run_bench("PB Response(LoginRsp)", rsp_login, pb_w, pb_r, kFastIters);
  run_bench("PB Request(Order)", req_order, pb_w, pb_r, kFastIters);
  run_bench("PB Response(Trade)", rsp_trade, pb_w, pb_r, kFastIters);
  run_bench("PB Flat Order", ord, pb_w, pb_r, kFastIters);
  run_bench("PB MarketTick", tick, pb_w, pb_r, kMedIters);

  std::printf("\n=== JSON ===\n");
  auto json_w = [](const auto& v, std::string& out) {
    return iguana::to_json(v, out);
  };
  auto json_r = [](auto& v, std::string_view in) {
    return iguana::from_json(v, in);
  };
  run_bench("JSON Order", ord, json_w, json_r, kMedIters);
  run_bench("JSON OrderNoFloat", ord_nf, json_w, json_r, kMedIters);
  run_bench("JSON MarketTick", tick, json_w, json_r, kSlowIters);

  std::printf("\n=== MessagePack ===\n");
  auto mp_w_map = [](const auto& v, std::string& out) {
    return iguana::to_msgpack(v, out);
  };
  auto mp_r_map = [](auto& v, std::string_view in) {
    return iguana::from_msgpack(v, in);
  };
  auto mp_w_arr = [](const auto& v, std::string& out) {
    return iguana::to_msgpack(v, out, {.struct_as_array = true});
  };
  auto mp_r_arr = [](auto& v, std::string_view in) {
    return iguana::from_msgpack(v, in, {.struct_as_array = true});
  };
  run_bench("MsgPack Order(map)", ord, mp_w_map, mp_r_map, kMedIters);
  run_bench("MsgPack Order(arr)", ord, mp_w_arr, mp_r_arr, kMedIters);
  run_bench("MsgPack MarketTick(map)", tick, mp_w_map, mp_r_map, kSlowIters);

  std::printf("\n=== CBOR ===\n");
  auto cbor_w_map = [](const auto& v, std::string& out) {
    return iguana::to_cbor(v, out);
  };
  auto cbor_r_map = [](auto& v, std::string_view in) {
    return iguana::from_cbor(v, in);
  };
  auto cbor_w_arr = [](const auto& v, std::string& out) {
    return iguana::to_cbor(v, out, {.struct_as_array = true});
  };
  auto cbor_r_arr = [](auto& v, std::string_view in) {
    return iguana::from_cbor(v, in, {.struct_as_array = true});
  };
  run_bench("CBOR Order(map)", ord, cbor_w_map, cbor_r_map, kMedIters);
  run_bench("CBOR Order(arr)", ord, cbor_w_arr, cbor_r_arr, kMedIters);
  run_bench("CBOR MarketTick(map)", tick, cbor_w_map, cbor_r_map, kSlowIters);

  std::printf("\n=== YAML ===\n");
  auto yaml_w = [](const auto& v, std::string& out) {
    return iguana::to_yaml(v, out);
  };
  auto yaml_r = [](auto& v, std::string_view in) {
    return iguana::from_yaml(v, in);
  };
  run_bench("YAML Order", ord, yaml_w, yaml_r, kSlowIters);

  std::printf("\n=== TOML ===\n");
  auto toml_w = [](const auto& v, std::string& out) {
    return iguana::to_toml(v, out);
  };
  auto toml_r = [](auto& v, std::string_view in) {
    return iguana::from_toml(v, in);
  };
  run_bench("TOML Order", ord, toml_w, toml_r, kSlowIters);
  run_bench("TOML MarketTick", tick, toml_w, toml_r, kSlowIters);

  std::printf("\n=== INI ===\n");
  auto ini_w = [](const auto& v, std::string& out) {
    return iguana::to_ini(v, out);
  };
  auto ini_r = [](auto& v, std::string_view in) {
    return iguana::from_ini(v, in);
  };
  run_bench("INI Order", ord, ini_w, ini_r, kSlowIters);
  run_bench("INI MarketTick", tick, ini_w, ini_r, kSlowIters);

  return 0;
}
