#pragma once

#include "iguana/core/config.hpp"

#if IGUANA_HAS_CXX26_REFLECTION

#include <array>
#include <cstddef>
#include <meta>
#include <string_view>
#include <tuple>
#include <type_traits>

#include "iguana/reflect/attrs.hpp"
#include "iguana/reflect/meta_config.hpp"

namespace iguana::refl::detail {

// C++26 P2996 reflection backend skeleton adhering to the same contract as
// backend_cxx20<T>, allowing seamless future switching in meta<T>.
template <typename T>
struct backend_cxx26 {
  using type = std::remove_cvref_t<T>;

  static consteval auto collect_members() {
    constexpr auto ctx = std::meta::access_context::current();
    return std::define_static_array(
        std::meta::nonstatic_data_members_of(^^type, ctx));
  }

  static constexpr auto members = collect_members();
  static constexpr size_t count = members.size();

  static consteval std::array<std::string_view, count> field_names() noexcept {
    std::array<std::string_view, count> names{};
    for (size_t i = 0; i < count; ++i) {
      names[i] = normalize_member_name(std::meta::identifier_of(members[i]));
    }
    return names;
  }

  template <size_t I>
  using field_value_type =
      std::remove_cvref_t<typename[:std::meta::type_of(members[I]):]>;

  template <size_t I>
  static constexpr auto& get(type& obj) noexcept {
    return obj.[:members[I]:];
  }

  template <size_t I>
  static constexpr const auto& get(const type& obj) noexcept {
    return obj.[:members[I]:];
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
    return std::meta::identifier_of(members[I]);
  }
};

}  // namespace iguana::refl::detail

#endif  // IGUANA_HAS_CXX26_REFLECTION
