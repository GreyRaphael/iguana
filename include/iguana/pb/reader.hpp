#pragma once

#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include "iguana/codec/cursor.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/pb/schema.hpp"
#include "iguana/pb/wire.hpp"
#include "iguana/reflect/meta.hpp"

namespace iguana::pb::detail {

template <encoding_mode Mode, typename T>
[[nodiscard]] inline expected<void, error> read_scalar_payload(
    codec::binary_cursor& cur, T& val) noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (std::same_as<U, sint32>) {
    auto v = decode_varint(cur);
    if (!v) return unexpected<error>(v.error());
    val.value = decode_zigzag32(static_cast<uint32_t>(*v));
    return {};
  }
  else if constexpr (std::same_as<U, sint64>) {
    auto v = decode_varint(cur);
    if (!v) return unexpected<error>(v.error());
    val.value = decode_zigzag64(*v);
    return {};
  }
  else if constexpr (std::same_as<U, fixed32> || std::same_as<U, sfixed32> ||
                     std::same_as<U, fixed64> || std::same_as<U, sfixed64>) {
    auto v = cur.read_le<typename U::value_type>();
    if (!v) return unexpected<error>(v.error());
    val.value = *v;
    return {};
  }
  else if constexpr (std::same_as<U, float> || std::same_as<U, double>) {
    auto v = cur.read_le<U>();
    if (!v) return unexpected<error>(v.error());
    val = *v;
    return {};
  }
  else if constexpr (Mode == encoding_mode::zigzag) {
    auto v = decode_varint(cur);
    if (!v) return unexpected<error>(v.error());
    if constexpr (sizeof(U) <= 4) {
      val = static_cast<U>(decode_zigzag32(static_cast<uint32_t>(*v)));
    }
    else {
      val = static_cast<U>(decode_zigzag64(*v));
    }
    return {};
  }
  else if constexpr (Mode == encoding_mode::fixed) {
    auto v = cur.read_le<U>();
    if (!v) return unexpected<error>(v.error());
    val = *v;
    return {};
  }
  else if constexpr (bool_type<U>) {
    auto v = decode_varint(cur);
    if (!v) return unexpected<error>(v.error());
    val = (*v != 0);
    return {};
  }
  else if constexpr (integral_type<U>) {
    auto v = decode_varint(cur);
    if (!v) return unexpected<error>(v.error());
    val = static_cast<U>(*v);
    return {};
  }
  else if constexpr (enum_type<U>) {
    auto v = decode_varint(cur);
    if (!v) return unexpected<error>(v.error());
    val = static_cast<U>(static_cast<std::underlying_type_t<U>>(*v));
    return {};
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported scalar type in pb::reader");
    return cur.make_err(errc::unsupported_type, "unsupported scalar type");
  }
}

template <typename T>
[[nodiscard]] expected<void, error> read_pb_message(codec::binary_cursor& cur,
                                                    T& msg,
                                                    const read_options& opts,
                                                    uint32_t depth);

template <encoding_mode Mode, typename T>
[[nodiscard]] expected<void, error> read_pb_field(
    codec::binary_cursor& cur, wire_type wt, uint32_t field_no, T& val,
    const read_options& opts, uint32_t depth) {
  using U = std::remove_cvref_t<T>;

  if constexpr (is_packed_eligible<U>()) {
    if (wt != scalar_wire_type<U, Mode>()) {
      return cur.make_err(errc::wire_type_mismatch,
                          "wire type mismatch for scalar field");
    }
    return read_scalar_payload<Mode>(cur, val);
  }
  else if constexpr (string_like<U>) {
    if (wt != wire_type::length_delimited) {
      return cur.make_err(errc::wire_type_mismatch,
                          "expected length_delimited wire type for string");
    }
    auto len_res = decode_length(cur);
    if (!len_res) return unexpected<error>(len_res.error());
    auto sv_res = cur.read_sv(*len_res);
    if (!sv_res) return unexpected<error>(sv_res.error());
    if constexpr (string_view_type<U>) {
      val = *sv_res;
    }
    else {
      val.assign(*sv_res);
    }
    return {};
  }
  else if constexpr (optional_type<U>) {
    if (!val.has_value()) {
      val.emplace();
    }
    return read_pb_field<Mode>(cur, wt, field_no, *val, opts, depth);
  }
  else if constexpr (unique_ptr_type<U>) {
    if (!val) {
      val = std::make_unique<typename U::element_type>();
    }
    return read_pb_field<Mode>(cur, wt, field_no, *val, opts, depth);
  }
  else if constexpr (shared_ptr_type<U>) {
    if (!val) {
      val = std::make_shared<typename U::element_type>();
    }
    return read_pb_field<Mode>(cur, wt, field_no, *val, opts, depth);
  }
  else if constexpr (sequence_container<U>) {
    using elem_t = typename U::value_type;
    if constexpr (is_packed_eligible<elem_t>()) {
      constexpr wire_type elem_wt = scalar_wire_type<elem_t, Mode>();
      if (wt == wire_type::length_delimited) {
        auto len_res = decode_length(cur);
        if (!len_res) return unexpected<error>(len_res.error());
        auto sub_res = cur.sub_cursor(*len_res);
        if (!sub_res) return unexpected<error>(sub_res.error());
        auto& sub = *sub_res;
        if constexpr (elem_wt == wire_type::fixed32) {
          if (sub.remaining() % 4 != 0) {
            return sub.make_err(errc::invalid_packed_length,
                                "invalid packed fixed32 byte length");
          }
        }
        else if constexpr (elem_wt == wire_type::fixed64) {
          if (sub.remaining() % 8 != 0) {
            return sub.make_err(errc::invalid_packed_length,
                                "invalid packed fixed64 byte length");
          }
        }
        while (!sub.eof()) {
          elem_t elem{};
          auto r = read_scalar_payload<Mode>(sub, elem);
          if (!r) return r;
          val.push_back(std::move(elem));
        }
        return {};
      }
      if (wt == elem_wt) {
        elem_t elem{};
        auto r = read_scalar_payload<Mode>(cur, elem);
        if (!r) return r;
        val.push_back(std::move(elem));
        return {};
      }
      return cur.make_err(errc::wire_type_mismatch,
                          "wire type mismatch for repeated scalar field");
    }
    else {
      if (wt != wire_type::length_delimited) {
        return cur.make_err(
            errc::wire_type_mismatch,
            "expected length_delimited wire type for repeated field");
      }
      elem_t elem{};
      auto r = read_pb_field<Mode>(cur, wt, field_no, elem, opts, depth);
      if (!r) return r;
      val.push_back(std::move(elem));
      return {};
    }
  }
  else if constexpr (map_container<U>) {
    if (wt != wire_type::length_delimited) {
      return cur.make_err(errc::wire_type_mismatch,
                          "expected length_delimited wire type for map entry");
    }
    auto len_res = decode_length(cur);
    if (!len_res) return unexpected<error>(len_res.error());
    auto sub_res = cur.sub_cursor(*len_res);
    if (!sub_res) return unexpected<error>(sub_res.error());
    auto& sub = *sub_res;

    using key_t = typename U::key_type;
    using mapped_t = typename U::mapped_type;
    key_t k{};
    mapped_t v{};

    while (!sub.eof()) {
      auto tag_res = decode_tag(sub);
      if (!tag_res) return unexpected<error>(tag_res.error());
      if (tag_res->field_number == 1 &&
          tag_res->type == scalar_wire_type<key_t, encoding_mode::normal>()) {
        auto r = read_pb_field<encoding_mode::normal>(
            sub, tag_res->type, 1, k, opts, depth + 1);
        if (!r) return r;
      }
      else if (tag_res->field_number == 2 &&
               tag_res->type == scalar_wire_type<mapped_t, Mode>()) {
        auto r = read_pb_field<Mode>(sub, tag_res->type, 2, v, opts, depth + 1);
        if (!r) return r;
      }
      else {
        auto sk = skip_unknown_field(sub, tag_res->type, tag_res->field_number,
                                     depth + 1, opts.max_depth);
        if (!sk) return sk;
      }
    }
    val.insert_or_assign(std::move(k), std::move(v));
    return {};
  }
  else if constexpr (refl::reflectable<U>) {
    if (wt != wire_type::length_delimited) {
      return cur.make_err(errc::wire_type_mismatch,
                          "expected length_delimited wire type for message");
    }
    auto len_res = decode_length(cur);
    if (!len_res) return unexpected<error>(len_res.error());
    auto sub_res = cur.sub_cursor(*len_res);
    if (!sub_res) return unexpected<error>(sub_res.error());
    return read_pb_message(*sub_res, val, opts, depth + 1);
  }
  else {
    static_assert(sizeof(U) == 0, "unsupported type in pb::reader");
    return cur.make_err(errc::unsupported_type, "unsupported protobuf type");
  }
}

template <typename T, size_t EntryIdx>
[[nodiscard]] expected<void, error> invoke_pb_entry(
    T& msg, codec::binary_cursor& cur, wire_type wt, uint32_t field_no,
    const read_options& opts, uint32_t depth) {
  using Meta = pb_meta<T>;
  constexpr pb_entry_desc desc = Meta::entries[EntryIdx];
  auto& field = refl::meta<T>::template get<desc.refl_index>(msg);
  using FT = std::remove_cvref_t<decltype(field)>;

  if constexpr (desc.is_variant) {
    using AltT = std::variant_alternative_t<desc.alt_index, FT>;
    if (field.index() != desc.alt_index) {
      field.template emplace<desc.alt_index>();
    }
    else if constexpr (!refl::reflectable<AltT>) {
      field.template emplace<desc.alt_index>();
    }
    return read_pb_field<desc.mode>(
        cur, wt, field_no, std::get<desc.alt_index>(field), opts, depth);
  }
  else {
    return read_pb_field<desc.mode>(cur, wt, field_no, field, opts, depth);
  }
}

template <typename T>
[[nodiscard]] expected<void, error> read_pb_message(codec::binary_cursor& cur,
                                                    T& msg,
                                                    const read_options& opts,
                                                    uint32_t depth) {
  if (depth > opts.max_depth) {
    return cur.make_err(errc::max_depth_exceeded,
                        "protobuf message nesting exceeds max_depth");
  }
  using U = std::remove_cvref_t<T>;
  using Meta = pb_meta<U>;

  size_t hint_idx = 0;
  while (!cur.eof()) {
    const std::byte* field_start = cur.cur();
    auto tag_res = decode_tag(cur);
    if (!tag_res) {
      return unexpected<error>(tag_res.error());
    }
    const uint32_t fn = tag_res->field_number;
    const wire_type wt = tag_res->type;

    if constexpr (Meta::wire_count == 0) {
      auto sk = skip_unknown_field(cur, wt, fn, depth, opts.max_depth);
      if (!sk) return sk;
      if constexpr (Meta::has_unknown_fields) {
        auto& uf = refl::meta<U>::template get<*Meta::unknown_fields_index>(msg);
        uf.append(reinterpret_cast<const char*>(field_start),
                  static_cast<size_t>(cur.cur() - field_start));
      }
    }
    else {
      std::optional<size_t> found_idx;
      if (hint_idx < Meta::wire_count &&
          Meta::entries[hint_idx].field_number == fn) {
        found_idx = hint_idx;
      }
      else if (hint_idx + 1 < Meta::wire_count &&
               Meta::entries[hint_idx + 1].field_number == fn) {
        found_idx = hint_idx + 1;
      }
      else {
        found_idx = Meta::tag_map.find(fn);
      }

      if (!found_idx) {
        auto sk = skip_unknown_field(cur, wt, fn, depth, opts.max_depth);
        if (!sk) return sk;
        if constexpr (Meta::has_unknown_fields) {
          auto& uf =
              refl::meta<U>::template get<*Meta::unknown_fields_index>(msg);
          uf.append(reinterpret_cast<const char*>(field_start),
                    static_cast<size_t>(cur.cur() - field_start));
        }
        continue;
      }

      hint_idx = *found_idx;
      using handler_t = expected<void, error> (*)(
          U&, codec::binary_cursor&, wire_type, uint32_t, const read_options&,
          uint32_t);
      constexpr auto dispatch_table =
          []<size_t... Is>(std::index_sequence<Is...>) {
            return std::array<handler_t, Meta::wire_count>{
                &invoke_pb_entry<U, Is>...};
          }(std::make_index_sequence<Meta::wire_count>{});

      auto res =
          dispatch_table[*found_idx](msg, cur, wt, fn, opts, depth);
      if (!res) {
        return res;
      }
    }
  }
  return {};
}

template <typename T>
[[nodiscard]] expected<void, error> read_pb_root(T& value,
                                                 std::string_view input,
                                                 const read_options& opts) {
  using U = std::remove_cvref_t<T>;
  static_assert(refl::reflectable<U>,
                "Protobuf root type must be a reflectable message struct");
  codec::binary_cursor cur(input);
  return read_pb_message(cur, value, opts, 0);
}

}  // namespace iguana::pb::detail
