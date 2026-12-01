#pragma once

#include <concepts>
#include <cstddef>
#include <string_view>
#include <tuple>
#include <type_traits>

#include "iguana/core/config.hpp"
#include "iguana/reflect/attrs.hpp"

namespace iguana::refl {

// Primary template left undefined; users specialize for non-aggregates or
// custom field metadata (aliases, skipped fields, protobuf tags, etc.).
template <typename T>
struct meta_config;

template <typename T>
concept has_meta_config = requires {
  meta_config<std::remove_cvref_t<T>>::fields;
};

// Reserved extension point for future intrusive / private-member reflection.
// Future friend macro or class hook can expose `static constexpr auto
// iguana_reflect_fields()` and grant friendship to `iguana::refl::reflect_access`.
struct reflect_access {
  template <typename T>
  static constexpr auto fields()
    requires requires { std::remove_cvref_t<T>::iguana_reflect_fields(); }
  {
    return std::remove_cvref_t<T>::iguana_reflect_fields();
  }
};

template <typename T>
concept has_intrusive_meta = requires {
  reflect_access::fields<T>();
};

template <typename Ptr>
struct member_ptr_traits;

template <typename MemberT, typename OwnerT>
struct member_ptr_traits<MemberT OwnerT::*> {
  using owner_type = OwnerT;
  using value_type = MemberT;
};

namespace detail {

template <auto V>
consteval std::string_view raw_nttp_signature() noexcept {
#if IGUANA_COMPILER_MSVC
  return __FUNCSIG__;
#else
  return __PRETTY_FUNCTION__;
#endif
}

#if IGUANA_COMPILER_MSVC
template <typename Ptr>
struct msvc_member_ptr_box {
  Ptr ptr;
};

template <typename Ptr>
msvc_member_ptr_box(Ptr) -> msvc_member_ptr_box<Ptr>;

template <typename T>
struct msvc_fake_owner {
  inline static std::remove_cvref_t<T> value{};
};

template <auto MemberPtr>
inline constexpr auto msvc_wrapped_member_ptr = msvc_member_ptr_box{
    &(msvc_fake_owner<
        typename member_ptr_traits<decltype(MemberPtr)>::owner_type>::value.*
      MemberPtr)};

template <auto Box>
consteval std::string_view msvc_extract_ptr_name() noexcept {
  constexpr std::string_view sig = __FUNCSIG__;
  constexpr auto end = sig.rfind("}>");
  constexpr auto body = sig.substr(0, end);
  constexpr auto arrow = body.rfind("->");
  constexpr std::string_view raw_tail =
      (arrow != std::string_view::npos)
          ? body.substr(arrow + 2)
          : body.substr(body.find_last_of(".:") + 1);
  size_t len = raw_tail.size();
  while (len > 0 &&
         !(raw_tail[len - 1] == '_' ||
           (raw_tail[len - 1] >= 'a' && raw_tail[len - 1] <= 'z') ||
           (raw_tail[len - 1] >= 'A' && raw_tail[len - 1] <= 'Z') ||
           (raw_tail[len - 1] >= '0' && raw_tail[len - 1] <= '9'))) {
    --len;
  }
  return raw_tail.substr(0, len);
}
#endif

template <auto Ptr>
consteval std::string_view member_ptr_name() noexcept {
#if IGUANA_COMPILER_MSVC
  if constexpr (std::is_member_object_pointer_v<decltype(Ptr)> &&
                std::is_default_constructible_v<
                    typename member_ptr_traits<decltype(Ptr)>::owner_type>) {
    return msvc_extract_ptr_name<msvc_wrapped_member_ptr<Ptr>>();
  }
#endif
  constexpr std::string_view sample = raw_nttp_signature<0>();
  constexpr size_t prefix_len = sample.find('0');
  constexpr size_t suffix_len = sample.size() - prefix_len - 1;
  constexpr std::string_view raw = raw_nttp_signature<Ptr>();
  constexpr std::string_view body =
      raw.substr(prefix_len, raw.size() - prefix_len - suffix_len);

  constexpr size_t colon_pos = body.rfind("::");
  constexpr std::string_view tail =
      (colon_pos == std::string_view::npos) ? body : body.substr(colon_pos + 2);

  // Trim any trailing spaces or closing characters if present on some compilers.
  size_t end = tail.size();
  while (end > 0 &&
         !(tail[end - 1] == '_' ||
           (tail[end - 1] >= 'a' && tail[end - 1] <= 'z') ||
           (tail[end - 1] >= 'A' && tail[end - 1] <= 'Z') ||
           (tail[end - 1] >= '0' && tail[end - 1] <= '9'))) {
    --end;
  }
  return tail.substr(0, end);
}

constexpr std::string_view normalize_member_name(
    std::string_view name) noexcept {
  if (name.size() > 3 && name[0] == '_' && name[1] == '_' && name[2] == '_') {
    name.remove_prefix(3);
  }
  return name;
}

}  // namespace detail

template <auto MemberPtr, typename... Attrs>
struct field_descriptor {
  using owner_type =
      typename member_ptr_traits<std::remove_cvref_t<decltype(MemberPtr)>>::owner_type;
  using value_type =
      typename member_ptr_traits<std::remove_cvref_t<decltype(MemberPtr)>>::value_type;
  using attrs_type = std::tuple<Attrs...>;

  static constexpr auto member_ptr = MemberPtr;
  attrs_type attrs{};

  static constexpr bool is_skipped = has_attr_v<skip_t, attrs_type>;
  static constexpr bool is_required = has_attr_v<required_t, attrs_type>;

  static consteval std::string_view raw_name() noexcept {
    return detail::member_ptr_name<MemberPtr>();
  }

  static consteval std::string_view effective_name() noexcept {
    return get_alias_or(attrs_type{}, detail::normalize_member_name(raw_name()));
  }

  [[nodiscard]] static constexpr value_type& get(owner_type& obj) noexcept {
    return obj.*MemberPtr;
  }

  [[nodiscard]] static constexpr const value_type& get(
      const owner_type& obj) noexcept {
    return obj.*MemberPtr;
  }
};

template <auto MemberPtr, typename... Attrs>
[[nodiscard]] consteval auto field(Attrs... attrs) noexcept {
  return field_descriptor<MemberPtr, Attrs...>{std::tuple<Attrs...>{attrs...}};
}

}  // namespace iguana::refl

namespace iguana {
using refl::field;
using refl::meta_config;
using refl::reflect_access;
}  // namespace iguana
