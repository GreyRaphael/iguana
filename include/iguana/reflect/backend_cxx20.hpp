#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#include "iguana/core/concepts.hpp"
#include "iguana/core/config.hpp"
#include "iguana/reflect/detail/bind_gen.hpp"
#include "iguana/reflect/meta_config.hpp"

namespace iguana::refl::detail {

struct ubiq_variant {
  template <typename... Ts>
  operator std::variant<Ts...>();
};

struct ubiq_optional {
  template <typename T>
  operator std::optional<T>();
};

struct ubiq_unique_ptr {
  template <typename T, typename D>
  operator std::unique_ptr<T, D>();
};

struct ubiq_shared_ptr {
  template <typename T>
  operator std::shared_ptr<T>();
};

struct ubiq_std_string {
  template <typename Ch, typename Tr, typename Al>
  operator std::basic_string<Ch, Tr, Al>();
};

struct ubiq_std_string_view {
  template <typename Ch, typename Tr>
  operator std::basic_string_view<Ch, Tr>();
};

struct ubiq_std_array {
  template <typename T, size_t N>
  operator std::array<T, N>();
};

struct ubiq_tuple {
  template <typename... Ts>
  operator std::tuple<Ts...>();
};

struct ubiq_pair {
  template <typename A, typename B>
  operator std::pair<A, B>();
};

struct ubiq_container {
  template <typename T>
    requires(map_container<T> || set_container<T> || sequence_container<T>)
  operator T();
};

struct ubiq_any {
  template <typename T>
  operator T();
};

struct ubiq_integral {
  template <typename T>
    requires std::is_integral_v<T>
  operator T();
};

struct ubiq_nullptr {
  operator std::nullptr_t();
};

template <typename T, typename Probe, typename... Args>
concept braced_constructible_with = requires {
  T{{Args{}}..., {Probe{}}};
};

template <typename T, typename... Args>
consteval size_t aggregate_field_count_impl() noexcept {
  if constexpr (sizeof...(Args) >= max_aggregate_fields) {
    return sizeof...(Args);
  }
  else if constexpr (braced_constructible_with<T, ubiq_variant, Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_variant>();
  }
  else if constexpr (braced_constructible_with<T, ubiq_optional, Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_optional>();
  }
  else if constexpr (braced_constructible_with<T, ubiq_unique_ptr, Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_unique_ptr>();
  }
  else if constexpr (braced_constructible_with<T, ubiq_shared_ptr, Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_shared_ptr>();
  }
  else if constexpr (braced_constructible_with<T, ubiq_std_string, Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_std_string>();
  }
  else if constexpr (braced_constructible_with<T, ubiq_std_string_view,
                                               Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_std_string_view>();
  }
  else if constexpr (braced_constructible_with<T, ubiq_std_array, Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_std_array>();
  }
  else if constexpr (braced_constructible_with<T, ubiq_tuple, Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_tuple>();
  }
  else if constexpr (braced_constructible_with<T, ubiq_pair, Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_pair>();
  }
  else if constexpr (braced_constructible_with<T, ubiq_container, Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_container>();
  }
  else if constexpr (braced_constructible_with<T, ubiq_any, Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_any>();
  }
  else if constexpr (braced_constructible_with<T, ubiq_integral, Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_integral>();
  }
  else if constexpr (braced_constructible_with<T, ubiq_nullptr, Args...>) {
    return aggregate_field_count_impl<T, Args..., ubiq_nullptr>();
  }
  else {
    return sizeof...(Args);
  }
}

template <typename T>
consteval size_t aggregate_field_count() noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (std::is_empty_v<U>) {
    return 0;
  }
  else {
    return aggregate_field_count_impl<U>();
  }
}

template <typename Ptr>
struct member_ptr_box {
  Ptr ptr;
};

template <typename Ptr>
member_ptr_box(Ptr) -> member_ptr_box<Ptr>;

template <typename T>
struct fake_object_holder {
  inline static std::remove_cvref_t<T> value{};
};

// Keep wrapped member pointer at namespace scope for MSVC 17.8+ NTTP rules.
template <typename T, size_t I>
inline constexpr auto wrapped_member_ptr = member_ptr_box{
    std::get<I>(object_binder<std::remove_cvref_t<T>,
                              aggregate_field_count<T>()>::
                    to_ptr_tuple(fake_object_holder<T>::value))};

template <auto Box>
consteval std::string_view extract_member_name() noexcept {
#if IGUANA_COMPILER_MSVC
  constexpr std::string_view sig = __FUNCSIG__;
  constexpr auto end = sig.rfind("}>");
  constexpr auto body = sig.substr(0, end);
  constexpr auto arrow = body.rfind("->");
  if constexpr (arrow != std::string_view::npos) {
    return normalize_member_name(body.substr(arrow + 2));
  }
  constexpr auto dot = body.find_last_of(".:");
  return normalize_member_name(body.substr(dot + 1));
#elif IGUANA_COMPILER_CLANG
  constexpr std::string_view sig = __PRETTY_FUNCTION__;
  constexpr auto end = sig.rfind("}]");
  constexpr auto body = (end != std::string_view::npos)
                            ? sig.substr(0, end)
                            : sig.substr(0, sig.size() - 2);
  constexpr auto pos = body.find_last_of(":.");
  return normalize_member_name(body.substr(pos + 1));
#else
  constexpr std::string_view sig = __PRETTY_FUNCTION__;
  constexpr auto end = sig.rfind(")}");
  constexpr auto body = sig.substr(0, end);
  constexpr auto pos = body.find_last_of(":.");
  return normalize_member_name(body.substr(pos + 1));
#endif
}

template <typename T, size_t... Is>
consteval std::array<std::string_view, sizeof...(Is)>
extract_aggregate_names_impl(std::index_sequence<Is...>) noexcept {
  return {extract_member_name<wrapped_member_ptr<T, Is>>()...};
}

template <typename T>
concept is_cxx20_aggregate =
    std::is_aggregate_v<std::remove_cvref_t<T>> &&
    std::is_default_constructible_v<std::remove_cvref_t<T>> &&
    !std::is_union_v<std::remove_cvref_t<T>> &&
    !std::is_array_v<std::remove_cvref_t<T>> &&
    requires(std::remove_cvref_t<T>& obj) {
      object_binder<std::remove_cvref_t<T>,
                    aggregate_field_count<T>()>::to_ref_tuple(obj);
    };

template <typename T>
struct backend_cxx20 {
  using type = std::remove_cvref_t<T>;
  static constexpr size_t count = aggregate_field_count<type>();

  static consteval std::array<std::string_view, count> field_names() noexcept {
    if constexpr (count == 0) {
      return {};
    }
    else {
      return extract_aggregate_names_impl<type>(
          std::make_index_sequence<count>{});
    }
  }

  template <size_t I>
  using field_value_type = std::remove_cvref_t<
      std::tuple_element_t<I, decltype(object_binder<type, count>::to_ref_tuple(
                                  std::declval<type&>()))>>;

  template <size_t I>
  static constexpr auto& get(type& obj) noexcept {
    return std::get<I>(object_binder<type, count>::to_ref_tuple(obj));
  }

  template <size_t I>
  static constexpr const auto& get(const type& obj) noexcept {
    return std::get<I>(
        object_binder<const type, count>::to_ref_tuple(obj));
  }

  template <size_t I>
  static consteval std::tuple<> field_attrs() noexcept {
    return {};
  }

  template <size_t I>
  static consteval bool is_required() noexcept {
    return false;
  }

  template <size_t I>
  static consteval std::string_view raw_name() noexcept {
    return field_names()[I];
  }
};

}  // namespace iguana::refl::detail
