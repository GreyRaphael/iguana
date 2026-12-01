#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

#include "iguana/core/config.hpp"

namespace iguana::detail {

[[nodiscard]] constexpr uint64_t fnv1a_64(std::string_view sv) noexcept {
  uint64_t hash = 14695981039346656037ULL;
  for (unsigned char ch : sv) {
    hash ^= static_cast<uint64_t>(ch);
    hash *= 1099511628211ULL;
  }
  return hash;
}

[[nodiscard]] consteval size_t next_pow2(size_t n) noexcept {
  size_t p = 1;
  while (p < n) {
    p <<= 1;
  }
  return p;
}

struct string_map_entry {
  std::string_view key{};
  size_t value{0};
  constexpr bool operator==(const string_map_entry&) const noexcept = default;
};

template <size_t N>
class static_string_map {
 public:
  static constexpr size_t linear_threshold = 12;
  static constexpr bool use_hash = (N > linear_threshold);
  static constexpr size_t table_cap = use_hash ? next_pow2(N * 2) : 1;
  static constexpr uint32_t empty_slot = 0xFFFFFFFFu;

  consteval explicit static_string_map(
      const std::array<std::string_view, N>& keys) {
    for (size_t i = 0; i < N; ++i) {
      entries_[i] = string_map_entry{keys[i], i};
    }
    init_lookup();
  }

  consteval explicit static_string_map(
      const std::array<string_map_entry, N>& entries)
      : entries_(entries) {
    init_lookup();
  }

  [[nodiscard]] constexpr std::optional<size_t> find(
      std::string_view key) const noexcept {
    if constexpr (!use_hash) {
      for (size_t i = 0; i < N; ++i) {
        if (entries_[i].key.size() == key.size() && entries_[i].key == key) {
          return entries_[i].value;
        }
      }
      return std::nullopt;
    }
    else {
      const size_t mask = table_cap - 1;
      size_t idx = static_cast<size_t>(fnv1a_64(key)) & mask;
      while (true) {
        const uint32_t entry_idx = slots_[idx];
        if (entry_idx == empty_slot) {
          return std::nullopt;
        }
        const auto& e = entries_[entry_idx];
        if (e.key.size() == key.size() && e.key == key) {
          return e.value;
        }
        idx = (idx + 1) & mask;
      }
    }
  }

  [[nodiscard]] constexpr size_t size() const noexcept { return N; }
  [[nodiscard]] constexpr bool empty() const noexcept { return false; }

 private:
  consteval void init_lookup() {
    if constexpr (!use_hash) {
      for (size_t i = 0; i < N; ++i) {
        for (size_t j = i + 1; j < N; ++j) {
          if (entries_[i].key == entries_[j].key) {
            iguana::detail::consteval_fail("duplicate key in static_string_map");
          }
        }
      }
    }
    else {
      slots_.fill(empty_slot);
      const size_t mask = table_cap - 1;
      for (size_t i = 0; i < N; ++i) {
        size_t idx = static_cast<size_t>(fnv1a_64(entries_[i].key)) & mask;
        while (slots_[idx] != empty_slot) {
          if (entries_[slots_[idx]].key == entries_[i].key) {
            iguana::detail::consteval_fail("duplicate key in static_string_map");
          }
          idx = (idx + 1) & mask;
        }
        slots_[idx] = static_cast<uint32_t>(i);
      }
    }
  }

  std::array<string_map_entry, N> entries_{};
  std::array<uint32_t, table_cap> slots_{};
};

template <>
class static_string_map<0> {
 public:
  consteval static_string_map() noexcept = default;
  consteval explicit static_string_map(
      const std::array<std::string_view, 0>&) noexcept {}
  consteval explicit static_string_map(
      const std::array<string_map_entry, 0>&) noexcept {}

  [[nodiscard]] constexpr std::optional<size_t> find(
      std::string_view) const noexcept {
    return std::nullopt;
  }

  [[nodiscard]] constexpr size_t size() const noexcept { return 0; }
  [[nodiscard]] constexpr bool empty() const noexcept { return true; }
};

template <typename KeyT>
struct int_map_entry {
  KeyT key{};
  size_t value{0};
  constexpr bool operator==(const int_map_entry&) const noexcept = default;
};

template <typename KeyT>
consteval auto to_ordered_u64(KeyT k) noexcept -> uint64_t {
  if constexpr (std::is_enum_v<KeyT>) {
    return to_ordered_u64(static_cast<std::underlying_type_t<KeyT>>(k));
  }
  else if constexpr (std::is_signed_v<KeyT>) {
    const uint64_t bits = static_cast<uint64_t>(static_cast<int64_t>(k));
    return bits ^ (uint64_t{1} << 63);
  }
  else {
    return static_cast<uint64_t>(k);
  }
}

template <typename KeyT>
constexpr uint64_t key_to_ordered_u64(KeyT k) noexcept {
  if constexpr (std::is_enum_v<KeyT>) {
    return key_to_ordered_u64(static_cast<std::underlying_type_t<KeyT>>(k));
  }
  else if constexpr (std::is_signed_v<KeyT>) {
    const uint64_t bits = static_cast<uint64_t>(static_cast<int64_t>(k));
    return bits ^ (uint64_t{1} << 63);
  }
  else {
    return static_cast<uint64_t>(k);
  }
}

template <typename KeyT, size_t N, size_t DenseSize>
class static_int_map {
 public:
  static constexpr bool is_dense = (DenseSize > 0);
  static constexpr uint32_t empty_slot = 0xFFFFFFFFu;

  consteval explicit static_int_map(
      std::array<int_map_entry<KeyT>, N> entries) {
    // Insertion sort by ordered key value (guaranteed constexpr & duplicate
    // check).
    for (size_t i = 1; i < N; ++i) {
      auto cur = entries[i];
      size_t j = i;
      while (j > 0 && key_to_ordered_u64(entries[j - 1].key) >
                          key_to_ordered_u64(cur.key)) {
        entries[j] = entries[j - 1];
        --j;
      }
      entries[j] = cur;
    }
    for (size_t i = 1; i < N; ++i) {
      if (entries[i - 1].key == entries[i].key) {
        iguana::detail::consteval_fail("duplicate key in static_int_map");
      }
    }
    entries_ = entries;
    min_ord_ = key_to_ordered_u64(entries_[0].key);
    max_ord_ = key_to_ordered_u64(entries_[N - 1].key);
    if constexpr (is_dense) {
      dense_table_.fill(empty_slot);
      for (size_t i = 0; i < N; ++i) {
        const size_t offset =
            static_cast<size_t>(key_to_ordered_u64(entries_[i].key) - min_ord_);
        dense_table_[offset] = static_cast<uint32_t>(entries_[i].value);
      }
    }
  }

  [[nodiscard]] constexpr std::optional<size_t> find(KeyT key) const noexcept {
    const uint64_t ord = key_to_ordered_u64(key);
    if (ord < min_ord_ || ord > max_ord_) {
      return std::nullopt;
    }
    if constexpr (is_dense) {
      const uint32_t v = dense_table_[static_cast<size_t>(ord - min_ord_)];
      if (v == empty_slot) {
        return std::nullopt;
      }
      return static_cast<size_t>(v);
    }
    else {
      size_t lo = 0;
      size_t hi = N;
      while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const uint64_t mid_ord = key_to_ordered_u64(entries_[mid].key);
        if (mid_ord < ord) {
          lo = mid + 1;
        }
        else {
          hi = mid;
        }
      }
      if (lo < N && entries_[lo].key == key) {
        return entries_[lo].value;
      }
      return std::nullopt;
    }
  }

  [[nodiscard]] constexpr size_t size() const noexcept { return N; }
  [[nodiscard]] constexpr bool empty() const noexcept { return false; }

 private:
  uint64_t min_ord_{0};
  uint64_t max_ord_{0};
  std::array<int_map_entry<KeyT>, N> entries_{};
  std::array<uint32_t, is_dense ? DenseSize : 1> dense_table_{};
};

template <typename KeyT>
class static_int_map<KeyT, 0, 0> {
 public:
  static constexpr bool is_dense = false;

  consteval static_int_map() noexcept = default;
  consteval explicit static_int_map(
      const std::array<int_map_entry<KeyT>, 0>&) noexcept {}

  [[nodiscard]] constexpr std::optional<size_t> find(KeyT) const noexcept {
    return std::nullopt;
  }
  [[nodiscard]] constexpr size_t size() const noexcept { return 0; }
  [[nodiscard]] constexpr bool empty() const noexcept { return true; }
};

template <typename KeyT, size_t N>
consteval size_t compute_dense_size(
    const std::array<int_map_entry<KeyT>, N>& entries) noexcept {
  if constexpr (N == 0) {
    return 0;
  }
  else {
    uint64_t min_ord = key_to_ordered_u64(entries[0].key);
    uint64_t max_ord = min_ord;
    for (size_t i = 1; i < N; ++i) {
      const uint64_t ord = key_to_ordered_u64(entries[i].key);
      if (ord < min_ord) min_ord = ord;
      if (ord > max_ord) max_ord = ord;
    }
    const uint64_t span = max_ord - min_ord;
    if (span <= 256) {
      return static_cast<size_t>(span + 1);
    }
    return 0;
  }
}

template <auto Entries>
consteval auto make_static_int_map() {
  using array_t = std::remove_cvref_t<decltype(Entries)>;
  using entry_t = typename array_t::value_type;
  using key_t = decltype(entry_t::key);
  constexpr size_t N = std::tuple_size_v<array_t>;
  if constexpr (N == 0) {
    return static_int_map<key_t, 0, 0>{};
  }
  else {
    constexpr size_t dense_size = compute_dense_size(Entries);
    return static_int_map<key_t, N, dense_size>(Entries);
  }
}

}  // namespace iguana::detail
