#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#include "iguana/codec/codec.hpp"
#include "iguana/codec/cursor.hpp"
#include "iguana/codec/sink.hpp"
#include "iguana/core/attrs.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/pb/wire.hpp"
#include "refl/attrs.hpp"
#include "refl/meta.hpp"
#include "refl/static_map.hpp"

namespace iguana::pb {

struct format {};

struct write_options {
  bool validate_utf8 = false;
};

struct read_options {
  uint32_t max_depth = 100;
  bool validate_utf8 = false;
  size_t max_message_size = max_pb_message_size;
};

// Schema attributes usable inside refl::meta_config<T> fields
template <uint32_t N>
struct tag_t : refl::attr_tag {
  static constexpr uint32_t value = N;
};

template <uint32_t N>
inline constexpr tag_t<N> tag{};

struct zigzag_t : refl::attr_tag {};
inline constexpr zigzag_t zigzag{};

struct fixed_t : refl::attr_tag {};
inline constexpr fixed_t fixed{};

struct bytes_t : refl::attr_tag {};
inline constexpr bytes_t bytes{};

template <uint32_t... Ns>
struct oneof_t : refl::attr_tag {
  static constexpr std::array<uint32_t, sizeof...(Ns)> values{Ns...};
};

template <uint32_t... Ns>
inline constexpr oneof_t<Ns...> oneof{};

struct unknown_fields_t : refl::attr_tag {};
inline constexpr unknown_fields_t unknown_fields{};

// Convenience wrapper types for zero-meta_config aggregate structs
struct sint32 {
  using value_type = int32_t;
  int32_t value{};
  constexpr auto operator<=>(const sint32&) const noexcept = default;
};

struct sint64 {
  using value_type = int64_t;
  int64_t value{};
  constexpr auto operator<=>(const sint64&) const noexcept = default;
};

struct fixed32 {
  using value_type = uint32_t;
  uint32_t value{};
  constexpr auto operator<=>(const fixed32&) const noexcept = default;
};

struct fixed64 {
  using value_type = uint64_t;
  uint64_t value{};
  constexpr auto operator<=>(const fixed64&) const noexcept = default;
};

struct sfixed32 {
  using value_type = int32_t;
  int32_t value{};
  constexpr auto operator<=>(const sfixed32&) const noexcept = default;
};

struct sfixed64 {
  using value_type = int64_t;
  int64_t value{};
  constexpr auto operator<=>(const sfixed64&) const noexcept = default;
};

namespace detail {

template <typename T>
struct is_tag_attr : std::false_type {};

template <uint32_t N>
struct is_tag_attr<tag_t<N>> : std::true_type {};

template <typename T>
struct is_oneof_attr : std::false_type {};

template <uint32_t... Ns>
struct is_oneof_attr<oneof_t<Ns...>> : std::true_type {};

template <typename T>
inline constexpr bool is_zigzag_wrapper_v =
    std::same_as<std::remove_cvref_t<T>, sint32> ||
    std::same_as<std::remove_cvref_t<T>, sint64>;

template <typename T>
inline constexpr bool is_fixed_wrapper_v =
    std::same_as<std::remove_cvref_t<T>, fixed32> ||
    std::same_as<std::remove_cvref_t<T>, fixed64> ||
    std::same_as<std::remove_cvref_t<T>, sfixed32> ||
    std::same_as<std::remove_cvref_t<T>, sfixed64>;

template <typename T>
inline constexpr bool is_pb_wrapper_v =
    is_zigzag_wrapper_v<T> || is_fixed_wrapper_v<T>;

template <typename T>
struct is_byte_array : std::false_type {};

template <size_t N>
struct is_byte_array<std::array<std::byte, N>> : std::true_type {};

template <typename T>
concept pb_bytes_type =
    (sequence_container<T> &&
     std::ranges::contiguous_range<std::remove_cvref_t<T>> &&
     std::same_as<typename std::remove_cvref_t<T>::value_type, std::byte>) ||
    (span_type<T> &&
     std::same_as<
         std::remove_cv_t<typename std::remove_cvref_t<T>::value_type>,
         std::byte>) ||
    is_byte_array<std::remove_cvref_t<T>>::value;

template <typename T>
struct pb_leaf_type {
  using type = std::remove_cvref_t<T>;
};

template <typename T>
struct pb_leaf_type<std::optional<T>> {
  using type = typename pb_leaf_type<T>::type;
};

template <typename T, typename D>
struct pb_leaf_type<std::unique_ptr<T, D>> {
  using type = typename pb_leaf_type<T>::type;
};

template <typename T>
struct pb_leaf_type<std::shared_ptr<T>> {
  using type = typename pb_leaf_type<T>::type;
};

template <sequence_container C>
struct pb_leaf_type<C> {
  using type = typename pb_leaf_type<typename C::value_type>::type;
};

template <set_container C>
struct pb_leaf_type<C> {
  using type = typename pb_leaf_type<typename C::value_type>::type;
};

template <typename T, size_t N>
  requires (!std::same_as<std::remove_cv_t<T>, std::byte>)
struct pb_leaf_type<std::array<T, N>> {
  using type = typename pb_leaf_type<T>::type;
};

template <typename T>
using pb_leaf_type_t = typename pb_leaf_type<std::remove_cvref_t<T>>::type;

template <typename K>
concept pb_valid_map_key =
    integral_type<K> || bool_type<K> || is_pb_wrapper_v<K> || string_like<K>;

template <typename T>
concept pb_repeated_container =
    sequence_container<T> || set_container<T> ||
    (std_array_type<T> && !pb_bytes_type<T>);

template <typename T>
[[nodiscard]] consteval bool contains_fixed_array() noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (pb_bytes_type<U>) {
    return false;
  }
  else if constexpr (std_array_type<U>) {
    return true;
  }
  else if constexpr (optional_type<U>) {
    return contains_fixed_array<typename U::value_type>();
  }
  else if constexpr (smart_ptr_type<U>) {
    return contains_fixed_array<typename U::element_type>();
  }
  else if constexpr (variant_type<U>) {
    return []<size_t... As>(std::index_sequence<As...>) {
      return (contains_fixed_array<std::variant_alternative_t<As, U>>() ||
              ...);
    }(std::make_index_sequence<std::variant_size_v<U>>{});
  }
  else {
    return false;
  }
}

template <typename T>
[[nodiscard]] consteval size_t variant_alt_count() noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (variant_type<U>) {
    constexpr size_t N = std::variant_size_v<U>;
    if constexpr (N > 0 &&
                  std::same_as<std::variant_alternative_t<0, U>, std::monostate>) {
      return N - 1;
    }
    else {
      return N;
    }
  }
  else {
    return 1;
  }
}

template <typename T>
[[nodiscard]] consteval bool has_monostate_first() noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (variant_type<U> && std::variant_size_v<U> > 0) {
    return std::same_as<std::variant_alternative_t<0, U>, std::monostate>;
  }
  else {
    return false;
  }
}

template <typename T>
concept has_pb_custom_writer =
    codec::has_custom_writer<std::remove_cvref_t<T>, format,
                             codec::byte_sink<std::string>, write_options>;

template <typename T>
concept has_pb_custom_reader =
    codec::has_custom_reader<std::remove_cvref_t<T>, format,
                             codec::binary_cursor, read_options>;

template <typename T>
concept has_pb_custom = has_pb_custom_writer<T> || has_pb_custom_reader<T>;

template <typename T>
concept has_pb_custom_wire = requires {
  { custom_codec<std::remove_cvref_t<T>, format>::wire }
      -> std::convertible_to<wire_type>;
};

template <typename T>
concept has_pb_custom_is_default = requires(const std::remove_cvref_t<T>& v) {
  { custom_codec<std::remove_cvref_t<T>, format>::is_default(v) }
      -> std::same_as<bool>;
};

template <typename T>
concept has_pb_custom_proto_name = requires {
  { custom_codec<std::remove_cvref_t<T>, format>::proto_type_name }
      -> std::convertible_to<std::string_view>;
};

template <typename T>
[[nodiscard]] consteval wire_type custom_pb_wire_type() noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (has_pb_custom_wire<U>) {
    constexpr wire_type wt =
        static_cast<wire_type>(custom_codec<U, format>::wire);
    static_assert(wt == wire_type::varint || wt == wire_type::fixed64 ||
                      wt == wire_type::length_delimited ||
                      wt == wire_type::fixed32,
                  "custom_codec<T, pb::format>::wire must be varint, fixed32, "
                  "fixed64, or length_delimited");
    return wt;
  }
  else {
    return wire_type::length_delimited;
  }
}

enum class encoding_mode : uint8_t { normal = 0, zigzag = 1, fixed = 2, bytes = 3 };

template <typename ScalarT, encoding_mode Mode>
[[nodiscard]] consteval wire_type scalar_wire_type() noexcept {
  using U = std::remove_cvref_t<ScalarT>;
  if constexpr (has_pb_custom<U>) {
    return custom_pb_wire_type<U>();
  }
  else if constexpr (is_zigzag_wrapper_v<U> || Mode == encoding_mode::zigzag) {
    return wire_type::varint;
  }
  else if constexpr (std::same_as<U, fixed32> || std::same_as<U, sfixed32> ||
                     std::same_as<U, float>) {
    return wire_type::fixed32;
  }
  else if constexpr (std::same_as<U, fixed64> || std::same_as<U, sfixed64> ||
                     std::same_as<U, double>) {
    return wire_type::fixed64;
  }
  else if constexpr (Mode == encoding_mode::fixed) {
    if constexpr (sizeof(U) == 4) {
      return wire_type::fixed32;
    }
    else {
      return wire_type::fixed64;
    }
  }
  else if constexpr (integral_type<U> || bool_type<U> || enum_type<U>) {
    return wire_type::varint;
  }
  else if constexpr (string_like<U> || pb_bytes_type<U> ||
                     Mode == encoding_mode::bytes ||
                     refl::reflectable<U> || sequence_container<U> ||
                     set_container<U> || std_array_type<U> || map_container<U>) {
    return wire_type::length_delimited;
  }
  else if constexpr (optional_type<U>) {
    return scalar_wire_type<typename U::value_type, Mode>();
  }
  else if constexpr (smart_ptr_type<U>) {
    return scalar_wire_type<typename U::element_type, Mode>();
  }
  else {
    return wire_type::length_delimited;
  }
}

template <typename T>
[[nodiscard]] constexpr bool is_packed_eligible() noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (has_pb_custom<U>) {
    return false;
  }
  else {
    return arithmetic_type<U> || bool_type<U> ||
           (enum_type<U> && !std::same_as<U, std::byte>) ||
           is_pb_wrapper_v<U>;
  }
}

struct pb_entry_desc {
  size_t refl_index{0};
  size_t alt_index{0};  // std::variant alternative index (0 for non-variant)
  bool is_variant{false};
  uint32_t field_number{0};
  encoding_mode mode{encoding_mode::normal};
};

template <typename T>
struct pb_meta {
  using type = std::remove_cvref_t<T>;
  static constexpr size_t refl_count = refl::meta<type>::count;

 private:
  template <size_t I>
  static consteval bool is_unknown_field_at() noexcept {
    return refl::meta<type>::template field_info<I>::template has_attr<
        unknown_fields_t>;
  }

  static consteval size_t count_unknown_fields() noexcept {
    size_t cnt = 0;
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      (([&] {
         if constexpr (is_unknown_field_at<Is>()) {
           using FT =
               typename refl::meta<type>::template field_info<Is>::value_type;
           static_assert(std::same_as<FT, std::string>,
                         "pb::unknown_fields member must have type std::string");
           ++cnt;
         }
       })(),
       ...);
    }(std::make_index_sequence<refl_count>{});
    return cnt;
  }

  static consteval std::optional<size_t> find_unknown_field_index() noexcept {
    std::optional<size_t> res;
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      (([&] {
         if constexpr (is_unknown_field_at<Is>()) {
           res = Is;
         }
       })(),
       ...);
    }(std::make_index_sequence<refl_count>{});
    return res;
  }

  template <size_t I>
  static consteval encoding_mode compute_encoding_mode() noexcept {
    using FI = refl::meta<type>::template field_info<I>;
    using Leaf = pb_leaf_type_t<typename FI::value_type>;
    constexpr bool has_zz = FI::template has_attr<zigzag_t>;
    constexpr bool has_fx = FI::template has_attr<fixed_t>;
    constexpr bool has_by = FI::template has_attr<bytes_t> ||
                            FI::template has_attr<iguana::binary_t>;
    static_assert(!(has_zz && has_fx),
                  "pb::zigzag and pb::fixed are mutually exclusive");
    static_assert(!has_zz || std::same_as<Leaf, int32_t> ||
                      std::same_as<Leaf, int64_t>,
                  "pb::zigzag requires int32_t or int64_t");
    static_assert(!has_fx || std::same_as<Leaf, int32_t> ||
                      std::same_as<Leaf, uint32_t> ||
                      std::same_as<Leaf, int64_t> ||
                      std::same_as<Leaf, uint64_t>,
                  "pb::fixed requires 32-bit or 64-bit integer");
    static_assert(
        !has_by || string_like<Leaf> || pb_bytes_type<Leaf>,
        "pb::bytes / iguana::binary requires std::string, std::string_view, or byte container");
    if constexpr (has_zz) {
      return encoding_mode::zigzag;
    }
    else if constexpr (has_fx) {
      return encoding_mode::fixed;
    }
    else if constexpr (has_by) {
      return encoding_mode::bytes;
    }
    else {
      return encoding_mode::normal;
    }
  }

  static consteval size_t count_wire_entries() noexcept {
    size_t cnt = 0;
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      (([&] {
         if constexpr (!is_unknown_field_at<Is>()) {
           using FT =
               typename refl::meta<type>::template field_info<Is>::value_type;
           cnt += variant_alt_count<FT>();
         }
       })(),
       ...);
    }(std::make_index_sequence<refl_count>{});
    return cnt;
  }

 public:
  static constexpr size_t unknown_fields_count = count_unknown_fields();
  static_assert(unknown_fields_count <= 1,
                "at most one pb::unknown_fields member is allowed per message");
  static constexpr std::optional<size_t> unknown_fields_index =
      find_unknown_field_index();
  static constexpr bool has_unknown_fields = unknown_fields_index.has_value();

  static constexpr size_t wire_count = count_wire_entries();

 private:
  template <typename FI>
  static constexpr uint32_t field_tag_or(uint32_t fallback) noexcept {
    if constexpr (FI::template has_attr_if<is_tag_attr>) {
      constexpr auto tag = FI::template get_attr_if<is_tag_attr>();
      return tag.value;
    }
    else {
      return fallback;
    }
  }

  template <typename FI, size_t I, size_t KAlts, size_t AltOffset,
            encoding_mode Mode>
  static constexpr void append_oneof_entries(
      std::array<pb_entry_desc, wire_count>& arr, size_t& out_idx,
      uint32_t& next_auto_tag) {
    if constexpr (FI::template has_attr_if<is_oneof_attr>) {
      constexpr auto oo = FI::template get_attr_if<is_oneof_attr>();
      static_assert(
          oo.values.size() == KAlts,
          "pb::oneof tag count must match non-monostate variant alternatives");
      for (size_t j = 0; j < KAlts; ++j) {
        const uint32_t fn = oo.values[j];
        if (!is_valid_field_number(fn)) {
          iguana::detail::consteval_fail("invalid protobuf field number");
        }
        arr[out_idx++] = pb_entry_desc{I, AltOffset + j, true, fn, Mode};
        if (fn >= next_auto_tag) {
          next_auto_tag = fn + 1;
        }
      }
    }
    else {
      const uint32_t base_fn = field_tag_or<FI>(next_auto_tag);
      for (size_t j = 0; j < KAlts; ++j) {
        const uint32_t fn = base_fn + static_cast<uint32_t>(j);
        if (!is_valid_field_number(fn)) {
          iguana::detail::consteval_fail("invalid protobuf field number");
        }
        arr[out_idx++] = pb_entry_desc{I, AltOffset + j, true, fn, Mode};
        if (fn >= next_auto_tag) {
          next_auto_tag = fn + 1;
        }
      }
    }
  }

  template <size_t I>
  static constexpr void append_field_entries(
      std::array<pb_entry_desc, wire_count>& arr, size_t& out_idx,
      uint32_t& next_auto_tag) {
    if constexpr (!is_unknown_field_at<I>()) {
      using FI = refl::meta<type>::template field_info<I>;
      using FT = typename FI::value_type;
      constexpr encoding_mode mode = compute_encoding_mode<I>();

      if constexpr (variant_type<FT>) {
        constexpr size_t k_alts = variant_alt_count<FT>();
        constexpr size_t alt_offset = has_monostate_first<FT>() ? 1 : 0;
        static_assert(k_alts > 0, "empty variant not supported in pb");
        append_oneof_entries<FI, I, k_alts, alt_offset, mode>(
            arr, out_idx, next_auto_tag);
      }
      else {
        const uint32_t fn = field_tag_or<FI>(next_auto_tag);
        if (!is_valid_field_number(fn)) {
          iguana::detail::consteval_fail("invalid protobuf field number");
        }
        arr[out_idx++] = pb_entry_desc{I, 0, false, fn, mode};
        if (fn >= next_auto_tag) {
          next_auto_tag = fn + 1;
        }
      }
    }
  }

  template <size_t... Is>
  static constexpr void build_entries_impl(
      std::array<pb_entry_desc, wire_count>& arr, size_t& out_idx,
      uint32_t& next_auto_tag, std::index_sequence<Is...>) {
    (append_field_entries<Is>(arr, out_idx, next_auto_tag), ...);
  }

  static consteval std::array<pb_entry_desc, wire_count> build_entries() {
    std::array<pb_entry_desc, wire_count> arr{};
    if constexpr (wire_count > 0) {
      size_t out_idx = 0;
      uint32_t next_auto_tag = 1;
      build_entries_impl(arr, out_idx, next_auto_tag,
                         std::make_index_sequence<refl_count>{});

      // Validate uniqueness of all field numbers at compile time
      for (size_t i = 0; i < wire_count; ++i) {
        for (size_t j = i + 1; j < wire_count; ++j) {
          if (arr[i].field_number == arr[j].field_number) {
            iguana::detail::consteval_fail("duplicate protobuf field number");
          }
        }
      }
    }
    return arr;
  }

  static consteval auto make_int_entries() noexcept {
    std::array<refl::int_map_entry<uint32_t>, wire_count> res{};
    for (size_t i = 0; i < wire_count; ++i) {
      res[i] = refl::int_map_entry<uint32_t>{entries[i].field_number, i};
    }
    return res;
  }

  static consteval bool compute_has_fixed_array() noexcept {
    bool found = false;
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      (([&] {
         if constexpr (!is_unknown_field_at<Is>()) {
           using FT =
               typename refl::meta<type>::template field_info<Is>::value_type;
           if constexpr (contains_fixed_array<FT>()) {
             found = true;
           }
         }
       })(),
       ...);
    }(std::make_index_sequence<refl_count>{});
    return found;
  }

 public:
  static constexpr bool has_fixed_array = compute_has_fixed_array();
  static constexpr std::array<pb_entry_desc, wire_count> entries =
      build_entries();

 private:
  static constexpr auto int_entries = make_int_entries();

 public:
  static constexpr auto tag_map =
      refl::make_static_int_map<int_entries>();

  [[nodiscard]] static consteval uint32_t field_number_for(
      size_t refl_idx, size_t alt_idx = 0) noexcept {
    for (size_t i = 0; i < wire_count; ++i) {
      if (entries[i].refl_index == refl_idx && entries[i].alt_index == alt_idx) {
        return entries[i].field_number;
      }
    }
    return 0;
  }

  template <size_t ReflIdx>
  static consteval encoding_mode mode_for() noexcept {
    return compute_encoding_mode<ReflIdx>();
  }
};

}  // namespace detail

}  // namespace iguana::pb

namespace refl {
template <>
inline constexpr bool is_reflect_excluded_v<iguana::pb::sint32> = true;
template <>
inline constexpr bool is_reflect_excluded_v<iguana::pb::sint64> = true;
template <>
inline constexpr bool is_reflect_excluded_v<iguana::pb::fixed32> = true;
template <>
inline constexpr bool is_reflect_excluded_v<iguana::pb::fixed64> = true;
template <>
inline constexpr bool is_reflect_excluded_v<iguana::pb::sfixed32> = true;
template <>
inline constexpr bool is_reflect_excluded_v<iguana::pb::sfixed64> = true;
}  // namespace refl

namespace std {
template <>
struct hash<iguana::pb::sint32> {
  size_t operator()(const iguana::pb::sint32& x) const noexcept {
    return std::hash<int32_t>{}(x.value);
  }
};
template <>
struct hash<iguana::pb::sint64> {
  size_t operator()(const iguana::pb::sint64& x) const noexcept {
    return std::hash<int64_t>{}(x.value);
  }
};
template <>
struct hash<iguana::pb::fixed32> {
  size_t operator()(const iguana::pb::fixed32& x) const noexcept {
    return std::hash<uint32_t>{}(x.value);
  }
};
template <>
struct hash<iguana::pb::fixed64> {
  size_t operator()(const iguana::pb::fixed64& x) const noexcept {
    return std::hash<uint64_t>{}(x.value);
  }
};
template <>
struct hash<iguana::pb::sfixed32> {
  size_t operator()(const iguana::pb::sfixed32& x) const noexcept {
    return std::hash<int32_t>{}(x.value);
  }
};
template <>
struct hash<iguana::pb::sfixed64> {
  size_t operator()(const iguana::pb::sfixed64& x) const noexcept {
    return std::hash<int64_t>{}(x.value);
  }
};
}  // namespace std
