#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <optional>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#include "iguana/core/concepts.hpp"
#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/core/static_map.hpp"
#include "iguana/reflect/attrs.hpp"
#include "iguana/reflect/backend_cxx20.hpp"
#include "iguana/reflect/backend_cxx26.hpp"
#include "iguana/reflect/meta_config.hpp"

namespace iguana::refl {

// Format-agnostic exclusion trait (e.g. wrapper types or custom codecs).
template <typename T>
inline constexpr bool is_reflect_excluded_v = false;

template <typename T>
concept reflectable =
    !is_reflect_excluded_v<std::remove_cvref_t<T>> &&
    !arithmetic_type<T> && !bool_type<T> && !char_type<T> && !enum_type<T> &&
    !string_like<T> && !optional_type<T> && !smart_ptr_type<T> &&
    !variant_type<T> && !pair_type<T> && !tuple_type<T> &&
    !fixed_array_type<T> && !map_container<T> && !set_container<T> &&
    !sequence_container<T> &&
    (has_meta_config<T> || has_intrusive_meta<T> ||
#if IGUANA_HAS_CXX26_REFLECTION
     std::is_class_v<std::remove_cvref_t<T>>
#else
     detail::is_cxx20_aggregate<T>
#endif
    );

namespace detail {

template <typename T>
consteval auto get_descriptor_tuple() noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (has_meta_config<U>) {
    return meta_config<U>::fields;
  }
  else {
    return reflect_access::fields<U>();
  }
}

template <typename Tuple, size_t... Is>
consteval size_t count_active_descriptors(
    std::index_sequence<Is...>) noexcept {
  return (size_t{0} + ... +
          (std::tuple_element_t<Is, Tuple>::is_skipped ? size_t{0}
                                                       : size_t{1}));
}

template <typename Tuple>
consteval size_t active_descriptor_count() noexcept {
  constexpr size_t N = std::tuple_size_v<Tuple>;
  if constexpr (N == 0) {
    return 0;
  }
  else {
    return count_active_descriptors<Tuple>(std::make_index_sequence<N>{});
  }
}

template <typename Tuple, size_t ActiveCount>
consteval std::array<size_t, ActiveCount> compute_active_indices() noexcept {
  std::array<size_t, ActiveCount> res{};
  constexpr size_t N = std::tuple_size_v<Tuple>;
  [&]<size_t... Is>(std::index_sequence<Is...>) {
    size_t pos = 0;
    (([&] {
       if constexpr (!std::tuple_element_t<Is, Tuple>::is_skipped) {
         res[pos++] = Is;
       }
     })(),
     ...);
  }(std::make_index_sequence<N>{});
  return res;
}

template <typename T, typename Visitor, typename Field, typename MetaInfo>
constexpr decltype(auto) invoke_visitor(Visitor& visitor, Field& field,
                                        MetaInfo info) {
  if constexpr (std::is_invocable_v<Visitor&, Field&, MetaInfo>) {
    return visitor(field, info);
  }
  else if constexpr (std::is_invocable_v<Visitor&, Field&, std::string_view>) {
    return visitor(field, info.name);
  }
  else if constexpr (std::is_invocable_v<Visitor&, Field&, std::string_view,
                                         size_t>) {
    return visitor(field, info.name, info.index);
  }
  else if constexpr (std::is_invocable_v<Visitor&, Field&>) {
    return visitor(field);
  }
  else {
    static_assert(sizeof(Visitor) == 0,
                  "visitor must accept (field&, field_info), "
                  "(field&, string_view), (field&, string_view, size_t), "
                  "or (field&)");
  }
}

template <typename Y>
consteval std::string_view raw_type_signature() noexcept {
#if IGUANA_COMPILER_MSVC
  return __FUNCSIG__;
#else
  return __PRETTY_FUNCTION__;
#endif
}

template <typename T>
struct is_expected_void : std::false_type {};

template <typename E>
struct is_expected_void<expected<void, E>> : std::true_type {};

}  // namespace detail

template <typename T>
struct meta {
  using type = std::remove_cvref_t<T>;
  static_assert(reflectable<type>, "T is not reflectable by iguana");

  static constexpr bool uses_descriptors =
      has_meta_config<type> || has_intrusive_meta<type>;

 private:
  static consteval auto resolve_descriptors() noexcept {
    if constexpr (uses_descriptors) {
      return detail::get_descriptor_tuple<type>();
    }
    else {
      return std::tuple<>{};
    }
  }

  using descriptor_tuple_t = decltype(resolve_descriptors());

#if IGUANA_HAS_CXX26_REFLECTION
  using auto_backend_t = detail::backend_cxx26<type>;
#else
  using auto_backend_t = detail::backend_cxx20<type>;
#endif

  static consteval size_t compute_count() noexcept {
    if constexpr (uses_descriptors) {
      return detail::active_descriptor_count<descriptor_tuple_t>();
    }
    else {
      return auto_backend_t::count;
    }
  }

 public:
  static constexpr size_t count = compute_count();

 private:
  static consteval std::array<size_t, count> compute_index_map() noexcept {
    if constexpr (uses_descriptors) {
      return detail::compute_active_indices<descriptor_tuple_t, count>();
    }
    else {
      std::array<size_t, count> arr{};
      for (size_t i = 0; i < count; ++i) {
        arr[i] = i;
      }
      return arr;
    }
  }

  static constexpr std::array<size_t, count> active_to_raw =
      compute_index_map();

  static consteval std::array<std::string_view, count> compute_names() noexcept {
    std::array<std::string_view, count> arr{};
    if constexpr (count > 0) {
      if constexpr (uses_descriptors) {
        [&]<size_t... Is>(std::index_sequence<Is...>) {
          ((arr[Is] = std::tuple_element_t<active_to_raw[Is],
                                           descriptor_tuple_t>::effective_name()),
           ...);
        }(std::make_index_sequence<count>{});
      }
      else {
        arr = auto_backend_t::field_names();
      }
    }
    return arr;
  }

 public:
  static constexpr std::array<std::string_view, count> names = compute_names();
  static constexpr iguana::detail::static_string_map<count> name_map{names};

  template <size_t ActiveIdx>
  struct field_info {
    static_assert(ActiveIdx < count, "field index out of range");
    static constexpr size_t index = ActiveIdx;
    static constexpr size_t raw_index = active_to_raw[ActiveIdx];
    static constexpr std::string_view name = names[ActiveIdx];

   private:
    static consteval auto compute_attrs() noexcept {
      if constexpr (uses_descriptors) {
        return std::get<raw_index>(resolve_descriptors()).attrs;
      }
      else {
        return auto_backend_t::template field_attrs<raw_index>();
      }
    }

    static consteval std::string_view compute_raw_name() noexcept {
      if constexpr (uses_descriptors) {
        return std::tuple_element_t<raw_index, descriptor_tuple_t>::raw_name();
      }
      else {
        return auto_backend_t::template raw_name<raw_index>();
      }
    }

    static consteval bool compute_required() noexcept {
      if constexpr (uses_descriptors) {
        return std::tuple_element_t<raw_index,
                                    descriptor_tuple_t>::is_required;
      }
      else {
        return auto_backend_t::template is_required<raw_index>();
      }
    }

    static consteval auto deduce_value_type() noexcept {
      if constexpr (uses_descriptors) {
        using desc_t = std::tuple_element_t<raw_index, descriptor_tuple_t>;
        return std::type_identity<
            std::remove_cvref_t<typename desc_t::value_type>>{};
      }
      else {
        return std::type_identity<
            typename auto_backend_t::template field_value_type<raw_index>>{};
      }
    }

   public:
    using attrs_type = decltype(compute_attrs());
    using value_type = typename decltype(deduce_value_type())::type;

    static constexpr std::string_view raw_name = compute_raw_name();
    static constexpr bool is_required = compute_required();
    static constexpr attrs_type attrs = compute_attrs();

    template <typename Tag>
    static constexpr bool has_attr = refl::has_attr_v<Tag, attrs_type>;

    template <template <typename> class Pred>
    static constexpr bool has_attr_if = refl::has_attr_if_v<Pred, attrs_type>;

    template <typename Tag>
    static consteval auto get_attr() noexcept {
      return refl::get_attr<Tag>(attrs);
    }

    template <template <typename> class Pred>
    static consteval auto get_attr_if() noexcept {
      return refl::get_attr_if<Pred>(attrs);
    }
  };

  template <size_t ActiveIdx>
  [[nodiscard]] static constexpr auto& get(type& obj) noexcept {
    static_assert(ActiveIdx < count, "field index out of range");
    constexpr size_t raw_idx = active_to_raw[ActiveIdx];
    if constexpr (uses_descriptors) {
      using desc_t = std::tuple_element_t<raw_idx, descriptor_tuple_t>;
      return desc_t::get(obj);
    }
    else {
      return auto_backend_t::template get<raw_idx>(obj);
    }
  }

  template <size_t ActiveIdx>
  [[nodiscard]] static constexpr const auto& get(const type& obj) noexcept {
    static_assert(ActiveIdx < count, "field index out of range");
    constexpr size_t raw_idx = active_to_raw[ActiveIdx];
    if constexpr (uses_descriptors) {
      using desc_t = std::tuple_element_t<raw_idx, descriptor_tuple_t>;
      return desc_t::get(obj);
    }
    else {
      return auto_backend_t::template get<raw_idx>(obj);
    }
  }
};

template <typename Obj, typename Visitor>
  requires reflectable<Obj>
IGUANA_FORCE_INLINE constexpr decltype(auto) for_each_field(
    Obj&& obj, Visitor&& visitor) {
  using T = std::remove_cvref_t<Obj>;
  constexpr size_t N = meta<T>::count;

  if constexpr (N == 0) {
    (void)obj;
    (void)visitor;
    if constexpr (std::is_invocable_v<Visitor&>) {
      return visitor();
    }
    else {
      return;
    }
  }
  else {
    using first_ret_t = decltype(detail::invoke_visitor<T>(
        visitor, meta<T>::template get<0>(obj),
        typename meta<T>::template field_info<0>{}));

    if constexpr (detail::is_expected_void<
                      std::remove_cvref_t<first_ret_t>>::value) {
      using exp_t = std::remove_cvref_t<first_ret_t>;
      exp_t result{};
      [&]<size_t... Is>(std::index_sequence<Is...>) {
        auto step = [&](auto idx_c) -> bool {
          constexpr size_t I = decltype(idx_c)::value;
          auto r = detail::invoke_visitor<T>(
              visitor, meta<T>::template get<I>(obj),
              typename meta<T>::template field_info<I>{});
          if (!r) {
            result = std::move(r);
            return false;
          }
          return true;
        };
        (step(std::integral_constant<size_t, Is>{}) && ...);
      }(std::make_index_sequence<N>{});
      return result;
    }
    else {
      if constexpr (!meta<T>::uses_descriptors && !IGUANA_HAS_CXX26_REFLECTION) {
        using binder_t = detail::object_binder<
            std::conditional_t<std::is_const_v<std::remove_reference_t<Obj>>,
                               const T, T>,
            N>;
        binder_t::visit(obj, [&](auto&... fields) {
          [&]<size_t... Is>(std::index_sequence<Is...>) {
            (detail::invoke_visitor<T>(
                 visitor, fields, typename meta<T>::template field_info<Is>{}),
             ...);
          }(std::make_index_sequence<N>{});
        });
      }
      else {
        [&]<size_t... Is>(std::index_sequence<Is...>) {
          (detail::invoke_visitor<T>(
               visitor, meta<T>::template get<Is>(obj),
               typename meta<T>::template field_info<Is>{}),
           ...);
        }(std::make_index_sequence<N>{});
      }
    }
  }
}

namespace detail {

template <typename T, size_t Base, size_t Count, typename Obj, typename Visitor>
IGUANA_FORCE_INLINE constexpr decltype(auto) dispatch_index_switch(
    Obj& obj, size_t idx, Visitor& visitor) {
  if constexpr (Count == 1) {
    (void)idx;
    return detail::invoke_visitor<T>(
        visitor, meta<T>::template get<Base>(obj),
        typename meta<T>::template field_info<Base>{});
  }
  else if constexpr (Count <= 8) {
    switch (idx - Base) {
      case 0:
        return detail::invoke_visitor<T>(
            visitor, meta<T>::template get<Base + 0>(obj),
            typename meta<T>::template field_info<Base + 0>{});
      case 1:
        if constexpr (Count > 2) {
          return detail::invoke_visitor<T>(
              visitor, meta<T>::template get<Base + 1>(obj),
              typename meta<T>::template field_info<Base + 1>{});
        }
        [[fallthrough]];
      case 2:
        if constexpr (Count > 3) {
          return detail::invoke_visitor<T>(
              visitor, meta<T>::template get<Base + 2>(obj),
              typename meta<T>::template field_info<Base + 2>{});
        }
        [[fallthrough]];
      case 3:
        if constexpr (Count > 4) {
          return detail::invoke_visitor<T>(
              visitor, meta<T>::template get<Base + 3>(obj),
              typename meta<T>::template field_info<Base + 3>{});
        }
        [[fallthrough]];
      case 4:
        if constexpr (Count > 5) {
          return detail::invoke_visitor<T>(
              visitor, meta<T>::template get<Base + 4>(obj),
              typename meta<T>::template field_info<Base + 4>{});
        }
        [[fallthrough]];
      case 5:
        if constexpr (Count > 6) {
          return detail::invoke_visitor<T>(
              visitor, meta<T>::template get<Base + 5>(obj),
              typename meta<T>::template field_info<Base + 5>{});
        }
        [[fallthrough]];
      case 6:
        if constexpr (Count > 7) {
          return detail::invoke_visitor<T>(
              visitor, meta<T>::template get<Base + 6>(obj),
              typename meta<T>::template field_info<Base + 6>{});
        }
        [[fallthrough]];
      default:
        return detail::invoke_visitor<T>(
            visitor, meta<T>::template get<Base + Count - 1>(obj),
            typename meta<T>::template field_info<Base + Count - 1>{});
    }
  }
  else {
    constexpr size_t Mid = Count / 2;
    if (idx < Base + Mid) {
      return dispatch_index_switch<T, Base, Mid>(obj, idx, visitor);
    }
    return dispatch_index_switch<T, Base + Mid, Count - Mid>(obj, idx, visitor);
  }
}

}  // namespace detail

template <typename Obj, typename Visitor>
  requires reflectable<Obj>
IGUANA_FORCE_INLINE constexpr decltype(auto) dispatch_by_index_unchecked(
    Obj& obj, size_t idx, Visitor&& visitor) {
  using T = std::remove_cvref_t<Obj>;
  constexpr size_t N = meta<T>::count;
  static_assert(N > 0, "dispatch_by_index_unchecked requires non-empty struct");
  if constexpr (N <= 32) {
    return detail::dispatch_index_switch<T, 0, N>(obj, idx, visitor);
  }
  else {
    using ret_t = decltype(detail::invoke_visitor<T>(
        visitor, meta<T>::template get<0>(obj),
        typename meta<T>::template field_info<0>{}));

    using fn_t = ret_t (*)(Obj&, Visitor&);
    constexpr auto table = [&]<size_t... Is>(std::index_sequence<Is...>) {
      return std::array<fn_t, N>{+[](Obj& o, Visitor& v) -> ret_t {
        return detail::invoke_visitor<T>(
            v, meta<T>::template get<Is>(o),
            typename meta<T>::template field_info<Is>{});
      }...};
    }(std::make_index_sequence<N>{});

    return table[idx](obj, visitor);
  }
}

template <typename Obj, typename Visitor>
  requires reflectable<Obj>
constexpr bool dispatch_by_index(Obj& obj, size_t idx, Visitor&& visitor) {
  using T = std::remove_cvref_t<Obj>;
  if constexpr (meta<T>::count == 0) {
    (void)obj;
    (void)idx;
    (void)visitor;
    return false;
  }
  else {
    if (idx >= meta<T>::count) {
      return false;
    }
    dispatch_by_index_unchecked(obj, idx, std::forward<Visitor>(visitor));
    return true;
  }
}

template <typename Obj, typename Visitor>
  requires reflectable<Obj>
constexpr auto dispatch_by_name(Obj& obj, std::string_view key,
                                Visitor&& visitor) {
  using T = std::remove_cvref_t<Obj>;
  if constexpr (meta<T>::count == 0) {
    (void)obj;
    (void)key;
    (void)visitor;
    return false;
  }
  else {
    using ret_t = decltype(detail::invoke_visitor<T>(
        visitor, meta<T>::template get<0>(obj),
        typename meta<T>::template field_info<0>{}));
    const auto idx = meta<T>::name_map.find(key);
    if constexpr (detail::is_expected_void<std::remove_cvref_t<ret_t>>::value) {
      using err_t = typename std::remove_cvref_t<ret_t>::error_type;
      if (!idx) {
        return expected<bool, err_t>{false};
      }
      auto r = dispatch_by_index_unchecked(obj, *idx,
                                           std::forward<Visitor>(visitor));
      if (!r) {
        return expected<bool, err_t>{unexpected<err_t>(std::move(r).error())};
      }
      return expected<bool, err_t>{true};
    }
    else {
      if (!idx) {
        return false;
      }
      dispatch_by_index_unchecked(obj, *idx, std::forward<Visitor>(visitor));
      return true;
    }
  }
}

template <typename Obj, typename Visitor>
  requires reflectable<Obj>
constexpr auto dispatch_by_name_with_hint(Obj& obj, std::string_view key,
                                          size_t& hint_idx, Visitor&& visitor) {
  using T = std::remove_cvref_t<Obj>;
  if constexpr (meta<T>::count == 0) {
    (void)obj;
    (void)key;
    (void)hint_idx;
    (void)visitor;
    return false;
  }
  else {
    using ret_t = decltype(detail::invoke_visitor<T>(
        visitor, meta<T>::template get<0>(obj),
        typename meta<T>::template field_info<0>{}));
    std::optional<size_t> idx;
    if (hint_idx < meta<T>::count && meta<T>::names[hint_idx] == key) {
      idx = hint_idx;
    }
    else {
      idx = meta<T>::name_map.find(key);
    }

    if constexpr (detail::is_expected_void<std::remove_cvref_t<ret_t>>::value) {
      using err_t = typename std::remove_cvref_t<ret_t>::error_type;
      if (!idx) {
        return expected<bool, err_t>{false};
      }
      hint_idx = *idx + 1;
      auto r = dispatch_by_index_unchecked(obj, *idx,
                                           std::forward<Visitor>(visitor));
      if (!r) {
        return expected<bool, err_t>{unexpected<err_t>(std::move(r).error())};
      }
      return expected<bool, err_t>{true};
    }
    else {
      if (!idx) {
        return false;
      }
      hint_idx = *idx + 1;
      dispatch_by_index_unchecked(obj, *idx, std::forward<Visitor>(visitor));
      return true;
    }
  }
}

template <typename T>
[[nodiscard]] consteval std::string_view type_name() noexcept {
  using U = std::remove_cvref_t<T>;
  constexpr std::string_view s = detail::raw_type_signature<int>();
  constexpr size_t p = s.find("int");
  constexpr size_t suf = s.size() - p - 3;
  constexpr std::string_view cur = detail::raw_type_signature<U>();
  std::string_view name = cur.substr(p, cur.size() - p - suf);
#if IGUANA_COMPILER_MSVC
  for (std::string_view prefix :
       {"struct ", "class ", "union ", "enum "}) {
    if (name.starts_with(prefix)) {
      name.remove_prefix(prefix.size());
      break;
    }
  }
#endif
  return name;
}

}  // namespace iguana::refl
