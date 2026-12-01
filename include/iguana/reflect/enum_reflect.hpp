#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

#include "iguana/core/config.hpp"
#include "iguana/core/static_map.hpp"

#if IGUANA_COMPILER_CLANG && defined(__has_warning)
#  if __has_warning("-Wenum-constexpr-conversion")
#    define IGUANA_HAS_ENUM_CONSTEXPR_WARNING 1
#  endif
#endif

#if defined(IGUANA_HAS_ENUM_CONSTEXPR_WARNING)
#  pragma clang diagnostic push
#  pragma clang diagnostic ignored "-Wenum-constexpr-conversion"
#endif

namespace iguana::refl {

// Optional user customization for sparse enums or custom enum names:
//   template <> struct iguana::enum_config<MyEnum> {
//     static constexpr std::array values = { MyEnum::A, MyEnum::B };
//     // OR:
//     // static constexpr std::array entries = {
//     //   std::pair{MyEnum::A, std::string_view{"alpha"}},
//     //   std::pair{MyEnum::B, std::string_view{"beta"}}
//     // };
//   };
template <typename E>
struct enum_config;

// Configurable probing bounds for automatic enum reflection.
template <typename E>
struct enum_range {
  static constexpr int min =
      std::is_signed_v<std::underlying_type_t<E>> ? -16 : 0;
  static constexpr int max = 64;
};

namespace detail {

template <typename E>
concept has_enum_entries = requires { enum_config<E>::entries; };

template <typename E>
concept has_enum_values = requires { enum_config<E>::values; };

template <auto V>
consteval std::string_view raw_enum_sig() noexcept {
#if IGUANA_COMPILER_MSVC
  return __FUNCSIG__;
#else
  return __PRETTY_FUNCTION__;
#endif
}

template <typename E, E V>
consteval std::pair<bool, std::string_view> try_enum_name() noexcept {
  constexpr std::string_view sample = raw_enum_sig<5>();
  constexpr size_t prefix_len = sample.find('5');
  constexpr size_t suffix_len = sample.size() - prefix_len - 1;
  constexpr std::string_view raw = raw_enum_sig<V>();
  constexpr std::string_view body =
      raw.substr(prefix_len, raw.size() - prefix_len - suffix_len);

  if constexpr (body.empty() || body.find(')') != std::string_view::npos ||
                body.find('(') != std::string_view::npos) {
    return {false, {}};
  }
  else {
    constexpr char first = body[0];
    if constexpr ((first >= '0' && first <= '9') || first == '-') {
      return {false, {}};
    }
    constexpr size_t colon = body.rfind("::");
    constexpr std::string_view tail =
        (colon == std::string_view::npos) ? body : body.substr(colon + 2);
    size_t end = tail.size();
    while (end > 0 &&
           !(tail[end - 1] == '_' ||
             (tail[end - 1] >= 'a' && tail[end - 1] <= 'z') ||
             (tail[end - 1] >= 'A' && tail[end - 1] <= 'Z') ||
             (tail[end - 1] >= '0' && tail[end - 1] <= '9'))) {
      --end;
    }
    return {end > 0, tail.substr(0, end)};
  }
}

template <typename E>
struct enum_entry {
  E value{};
  std::string_view name{};
};

template <typename E, int64_t... Is>
consteval size_t count_valid_enums(
    std::integer_sequence<int64_t, Is...>) noexcept {
  size_t cnt = 0;
  (([&] {
     if constexpr (try_enum_name<E, static_cast<E>(Is)>().first) {
       ++cnt;
     }
   })(),
   ...);
  return cnt;
}

template <typename E, int64_t... Is>
consteval auto collect_range_enums(
    std::integer_sequence<int64_t, Is...> seq) noexcept {
  constexpr size_t N = count_valid_enums<E>(seq);
  std::array<enum_entry<E>, N> arr{};
  size_t idx = 0;
  (([&] {
     constexpr auto res = try_enum_name<E, static_cast<E>(Is)>();
     if constexpr (res.first) {
       arr[idx++] = enum_entry<E>{static_cast<E>(Is), res.second};
     }
   })(),
   ...);
  return arr;
}

template <int64_t Min, size_t... Is>
consteval auto make_shifted_seq(std::index_sequence<Is...>) noexcept {
  return std::integer_sequence<int64_t, (Min + static_cast<int64_t>(Is))...>{};
}

template <typename E>
consteval auto build_enum_entries() noexcept {
  if constexpr (has_enum_entries<E>) {
    constexpr auto& src = enum_config<E>::entries;
    constexpr size_t N = std::size(src);
    std::array<enum_entry<E>, N> arr{};
    for (size_t i = 0; i < N; ++i) {
      arr[i] = enum_entry<E>{src[i].first, src[i].second};
    }
    return arr;
  }
  else if constexpr (has_enum_values<E>) {
    constexpr auto& vals = enum_config<E>::values;
    constexpr size_t N = std::size(vals);
    return [&]<size_t... Is>(std::index_sequence<Is...>) {
      std::array<enum_entry<E>, N> arr{};
      size_t idx = 0;
      ((arr[idx++] =
            enum_entry<E>{vals[Is], try_enum_name<E, vals[Is]>().second}),
       ...);
      return arr;
    }(std::make_index_sequence<N>{});
  }
  else {
    constexpr int64_t min_v = enum_range<E>::min;
    constexpr int64_t max_v = enum_range<E>::max;
    static_assert(max_v >= min_v, "enum_range<E>::max must be >= min");
    constexpr size_t span = static_cast<size_t>(max_v - min_v + 1);
    return collect_range_enums<E>(
        make_shifted_seq<min_v>(std::make_index_sequence<span >{}));
  }
}

template <typename E>
struct enum_reflection_cache {
  static constexpr auto entries = build_enum_entries<E>();
  static constexpr size_t count = entries.size();

  static consteval auto make_int_entries() noexcept {
    std::array<iguana::detail::int_map_entry<E>, count> res{};
    for (size_t i = 0; i < count; ++i) {
      res[i] = iguana::detail::int_map_entry<E>{entries[i].value, i};
    }
    return res;
  }

  static consteval auto make_str_entries() noexcept {
    std::array<iguana::detail::string_map_entry, count> res{};
    for (size_t i = 0; i < count; ++i) {
      res[i] = iguana::detail::string_map_entry{entries[i].name, i};
    }
    return res;
  }

  static constexpr auto int_entries = make_int_entries();
  static constexpr auto value_to_index =
      iguana::detail::make_static_int_map<int_entries>();
  static constexpr iguana::detail::static_string_map<count> name_to_index{
      make_str_entries()};
};

}  // namespace detail

template <typename E>
  requires std::is_enum_v<std::remove_cvref_t<E>>
[[nodiscard]] constexpr std::optional<std::string_view> enum_to_name(
    E value) noexcept {
  using Enum = std::remove_cvref_t<E>;
  using cache = detail::enum_reflection_cache<Enum>;
  if constexpr (cache::count == 0) {
    (void)value;
    return std::nullopt;
  }
  else {
    auto idx = cache::value_to_index.find(value);
    if (!idx) {
      return std::nullopt;
    }
    return cache::entries[*idx].name;
  }
}

template <typename E>
  requires std::is_enum_v<std::remove_cvref_t<E>>
[[nodiscard]] constexpr std::optional<std::remove_cvref_t<E>> name_to_enum(
    std::string_view name) noexcept {
  using Enum = std::remove_cvref_t<E>;
  using cache = detail::enum_reflection_cache<Enum>;
  if constexpr (cache::count == 0) {
    (void)name;
    return std::nullopt;
  }
  else {
    auto idx = cache::name_to_index.find(name);
    if (!idx) {
      return std::nullopt;
    }
    return cache::entries[*idx].value;
  }
}

template <typename E>
  requires std::is_enum_v<std::remove_cvref_t<E>>
[[nodiscard]] constexpr size_t enum_count() noexcept {
  return detail::enum_reflection_cache<std::remove_cvref_t<E>>::count;
}

}  // namespace iguana::refl

namespace iguana {
using refl::enum_config;
using refl::enum_range;
using refl::enum_to_name;
using refl::name_to_enum;
}  // namespace iguana

#if defined(IGUANA_HAS_ENUM_CONSTEXPR_WARNING)
#  pragma clang diagnostic pop
#  undef IGUANA_HAS_ENUM_CONSTEXPR_WARNING
#endif
