#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace iguana {

namespace detail {

template <template <typename...> class Template, typename T>
struct is_specialization_of : std::false_type {};

template <template <typename...> class Template, typename... Args>
struct is_specialization_of<Template, Template<Args...>> : std::true_type {};

template <template <typename...> class Template, typename T>
inline constexpr bool is_specialization_of_v =
    is_specialization_of<Template, std::remove_cvref_t<T>>::value;

template <typename T>
struct is_std_array : std::false_type {};

template <typename T, size_t N>
struct is_std_array<std::array<T, N>> : std::true_type {};

template <typename T>
struct is_std_span : std::false_type {};

template <typename T, size_t Extent>
struct is_std_span<std::span<T, Extent>> : std::true_type {};

template <typename T>
struct is_basic_string_char : std::false_type {};

template <typename Traits, typename Alloc>
struct is_basic_string_char<std::basic_string<char, Traits, Alloc>>
    : std::true_type {};

template <typename T>
struct is_basic_string_view_char : std::false_type {};

template <typename Traits>
struct is_basic_string_view_char<std::basic_string_view<char, Traits>>
    : std::true_type {};

}  // namespace detail

template <typename T>
concept char_type =
    std::same_as<std::remove_cvref_t<T>, char> ||
    std::same_as<std::remove_cvref_t<T>, wchar_t> ||
    std::same_as<std::remove_cvref_t<T>, char8_t> ||
    std::same_as<std::remove_cvref_t<T>, char16_t> ||
    std::same_as<std::remove_cvref_t<T>, char32_t>;

template <typename T>
concept bool_type = std::same_as<std::remove_cvref_t<T>, bool>;

template <typename T>
concept integral_type =
    std::integral<std::remove_cvref_t<T>> && !bool_type<T> && !char_type<T>;

template <typename T>
concept floating_type = std::floating_point<std::remove_cvref_t<T>>;

template <typename T>
concept arithmetic_type = integral_type<T> || floating_type<T>;

template <typename T>
concept enum_type = std::is_enum_v<std::remove_cvref_t<T>>;

template <typename T>
concept string_type = detail::is_basic_string_char<std::remove_cvref_t<T>>::value;

template <typename T>
concept string_view_type =
    detail::is_basic_string_view_char<std::remove_cvref_t<T>>::value;

template <typename T>
concept string_like = string_type<T> || string_view_type<T>;

template <typename T>
concept optional_type =
    detail::is_specialization_of_v<std::optional, T>;

template <typename T>
concept unique_ptr_type =
    detail::is_specialization_of_v<std::unique_ptr, T>;

template <typename T>
concept shared_ptr_type =
    detail::is_specialization_of_v<std::shared_ptr, T>;

template <typename T>
concept smart_ptr_type = unique_ptr_type<T> || shared_ptr_type<T>;

template <typename T>
concept variant_type =
    detail::is_specialization_of_v<std::variant, T>;

template <typename T>
concept pair_type =
    detail::is_specialization_of_v<std::pair, T>;

template <typename T>
concept tuple_type =
    detail::is_specialization_of_v<std::tuple, T>;

template <typename T>
concept std_array_type =
    detail::is_std_array<std::remove_cvref_t<T>>::value;

template <typename T>
concept c_array_type =
    std::is_array_v<std::remove_cvref_t<T>> &&
    (std::extent_v<std::remove_cvref_t<T>> > 0);

template <typename T>
concept span_type =
    detail::is_std_span<std::remove_cvref_t<T>>::value;

template <typename T>
concept fixed_array_type =
    std_array_type<T> || c_array_type<T> || span_type<T>;

template <typename T>
concept map_container =
    std::ranges::range<std::remove_cvref_t<T>> &&
    !string_like<T> && !fixed_array_type<T> &&
    requires(const std::remove_cvref_t<T>& c) {
      typename std::remove_cvref_t<T>::key_type;
      typename std::remove_cvref_t<T>::mapped_type;
      c.size();
    };

template <typename T>
concept set_container =
    std::ranges::range<std::remove_cvref_t<T>> &&
    !string_like<T> && !fixed_array_type<T> && !map_container<T> &&
    requires(const std::remove_cvref_t<T>& c) {
      typename std::remove_cvref_t<T>::key_type;
      typename std::remove_cvref_t<T>::value_type;
      c.size();
    };

template <typename T>
concept sequence_container =
    std::ranges::forward_range<std::remove_cvref_t<T>> &&
    !string_like<T> && !fixed_array_type<T> && !map_container<T> &&
    !set_container<T> &&
    requires(std::remove_cvref_t<T>& c,
             typename std::remove_cvref_t<T>::value_type v) {
      typename std::remove_cvref_t<T>::value_type;
      c.push_back(std::move(v));
    };

template <typename T>
concept byte_like =
    std::same_as<std::remove_cvref_t<T>, char> ||
    std::same_as<std::remove_cvref_t<T>, unsigned char> ||
    std::same_as<std::remove_cvref_t<T>, std::byte>;

}  // namespace iguana
