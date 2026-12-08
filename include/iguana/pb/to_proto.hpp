#pragma once

#include <charconv>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "iguana/core/concepts.hpp"
#include "iguana/pb/schema.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"

namespace iguana::pb {

struct proto_options {
  std::string_view package{};
  bool recursive = true;
};

namespace detail {

template <typename Int>
inline void append_int(std::string& out, Int v) {
  char buf[32];
  auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), v);
  (void)ec;
  out.append(buf, static_cast<size_t>(ptr - buf));
}

inline void append_u32(std::string& out, uint32_t v) {
  append_int(out, v);
}

template <typename T>
[[nodiscard]] inline const void* proto_type_token() noexcept {
  static constexpr char tok = 0;
  return &tok;
}

struct proto_emit_state {
  std::vector<const void*> visited;
  std::string defs;

  [[nodiscard]] bool mark_visited(const void* tok) {
    for (const void* p : visited) {
      if (p == tok) {
        return false;
      }
    }
    visited.push_back(tok);
    return true;
  }
};

[[nodiscard]] inline std::string_view short_type_name(
    std::string_view full) noexcept {
  const auto pos = full.rfind("::");
  return (pos == std::string_view::npos) ? full : full.substr(pos + 2);
}

template <typename T, encoding_mode Mode>
[[nodiscard]] std::string proto_scalar_type() {
  using U = std::remove_cvref_t<T>;
  if constexpr (has_pb_custom_proto_name<U>) {
    return std::string(
        static_cast<std::string_view>(custom_codec<U, format>::proto_type_name));
  }
  else if constexpr (has_pb_custom<U>) {
    constexpr wire_type wt = custom_pb_wire_type<U>();
    if constexpr (wt == wire_type::varint) {
      return "int64";
    }
    else if constexpr (wt == wire_type::fixed32) {
      return "fixed32";
    }
    else if constexpr (wt == wire_type::fixed64) {
      return "fixed64";
    }
    else {
      return "bytes";
    }
  }
  else if constexpr (std::same_as<U, sint32>) {
    return "sint32";
  }
  else if constexpr (std::same_as<U, sint64>) {
    return "sint64";
  }
  else if constexpr (std::same_as<U, fixed32>) {
    return "fixed32";
  }
  else if constexpr (std::same_as<U, fixed64>) {
    return "fixed64";
  }
  else if constexpr (std::same_as<U, sfixed32>) {
    return "sfixed32";
  }
  else if constexpr (std::same_as<U, sfixed64>) {
    return "sfixed64";
  }
  else if constexpr (bool_type<U>) {
    return "bool";
  }
  else if constexpr (std::same_as<U, float>) {
    return "float";
  }
  else if constexpr (std::same_as<U, double>) {
    return "double";
  }
  else if constexpr (Mode == encoding_mode::zigzag) {
    return sizeof(U) <= 4 ? "sint32" : "sint64";
  }
  else if constexpr (Mode == encoding_mode::fixed) {
    if constexpr (std::is_signed_v<U>) {
      return sizeof(U) <= 4 ? "sfixed32" : "sfixed64";
    }
    else {
      return sizeof(U) <= 4 ? "fixed32" : "fixed64";
    }
  }
  else if constexpr (integral_type<U>) {
    if constexpr (std::is_signed_v<U>) {
      return sizeof(U) <= 4 ? "int32" : "int64";
    }
    else {
      return sizeof(U) <= 4 ? "uint32" : "uint64";
    }
  }
  else if constexpr (pb_bytes_type<U>) {
    return "bytes";
  }
  else if constexpr (enum_type<U>) {
    return std::string(short_type_name(refl::type_name<U>()));
  }
  else if constexpr (string_like<U>) {
    return Mode == encoding_mode::bytes ? "bytes" : "string";
  }
  else if constexpr (refl::reflectable<U>) {
    return std::string(refl::meta<U>::struct_name());
  }
  else {
    return "bytes";
  }
}

template <typename U, size_t FieldIdx, size_t AltIdx>
inline void append_oneof_alt(std::string& out) {
  using Meta = pb_meta<U>;
  using FI = refl::meta<U>::template field_info<FieldIdx>;
  using FT = typename FI::value_type;
  using AltT = std::variant_alternative_t<AltIdx, FT>;
  constexpr encoding_mode mode = Meta::template mode_for<FieldIdx>();

  if constexpr (!std::same_as<AltT, std::monostate>) {
    constexpr uint32_t fn = Meta::field_number_for(FieldIdx, AltIdx);
    out.append("    ");
    out.append(proto_scalar_type<AltT, mode>());
    out.push_back(' ');
    out.append(FI::name);
    out.push_back('_');
    append_u32(out, static_cast<uint32_t>(AltIdx));
    out.append(" = ");
    append_u32(out, fn);
    out.append(";\n");
  }
}

template <typename U, size_t FieldIdx, size_t... As>
inline void append_oneof_alts(std::string& out, std::index_sequence<As...>) {
  (append_oneof_alt<U, FieldIdx, As>(out), ...);
}

template <typename U, size_t FieldIdx>
inline void append_proto_field(std::string& out) {
  using Meta = pb_meta<U>;
  using FI = refl::meta<U>::template field_info<FieldIdx>;
  if constexpr (!FI::template has_attr<unknown_fields_t>) {
    using FT = typename FI::value_type;
    constexpr encoding_mode mode = Meta::template mode_for<FieldIdx>();
    if constexpr (variant_type<FT>) {
      out.append("  oneof ");
      out.append(FI::name);
      out.append(" {\n");
      append_oneof_alts<U, FieldIdx>(
          out, std::make_index_sequence<std::variant_size_v<FT>>{});
      out.append("  }\n");
    }
    else {
      constexpr uint32_t fn = Meta::field_number_for(FieldIdx, 0);
      out.append("  ");
      if constexpr (optional_type<FT>) {
        out.append("optional ");
        out.append(proto_scalar_type<typename FT::value_type, mode>());
      }
      else if constexpr (pb_bytes_type<FT>) {
        out.append("bytes");
      }
      else if constexpr (pb_repeated_container<FT>) {
        out.append("repeated ");
        out.append(proto_scalar_type<typename FT::value_type, mode>());
      }
      else if constexpr (map_container<FT>) {
        static_assert(pb_valid_map_key<typename FT::key_type>,
                      "protobuf map key must be integral, bool, or string");
        out.append("map<");
        out.append(
            proto_scalar_type<typename FT::key_type, encoding_mode::normal>());
        out.append(", ");
        out.append(proto_scalar_type<typename FT::mapped_type, mode>());
        out.push_back('>');
      }
      else if constexpr (smart_ptr_type<FT>) {
        out.append("optional ");
        out.append(proto_scalar_type<typename FT::element_type, mode>());
      }
      else {
        out.append(proto_scalar_type<FT, mode>());
      }
      out.push_back(' ');
      out.append(FI::name);
      out.append(" = ");
      append_u32(out, fn);
      out.append(";\n");
    }
  }
}

template <typename U, size_t... Is>
inline void append_proto_fields(std::string& out, std::index_sequence<Is...>) {
  (append_proto_field<U, Is>(out), ...);
}

template <typename E>
inline void emit_proto_enum(proto_emit_state& st) {
  using Enum = std::remove_cvref_t<E>;
  if (!st.mark_visited(proto_type_token<Enum>())) {
    return;
  }
  constexpr auto& entries = refl::enum_entries<Enum>();
  using UT = std::underlying_type_t<Enum>;
  using CastT = std::conditional_t<std::is_signed_v<UT>, int64_t, uint64_t>;

  bool has_alias = false;
  for (size_t i = 0; i < entries.size() && !has_alias; ++i) {
    for (size_t j = i + 1; j < entries.size(); ++j) {
      if (static_cast<CastT>(entries[i].value) ==
          static_cast<CastT>(entries[j].value)) {
        has_alias = true;
        break;
      }
    }
  }

  st.defs.append("\nenum ");
  st.defs.append(short_type_name(refl::type_name<Enum>()));
  st.defs.append(" {\n");
  if (has_alias) {
    st.defs.append("  option allow_alias = true;\n");
  }
  for (const auto& entry : entries) {
    st.defs.append("  ");
    st.defs.append(entry.name);
    st.defs.append(" = ");
    append_int(st.defs, static_cast<CastT>(entry.value));
    st.defs.append(";\n");
  }
  st.defs.append("}\n");
}

inline void append_proto_header(std::string& out, const proto_options& opts) {
  out.append("syntax = \"proto3\";\n");
  if (!opts.package.empty()) {
    out.append("\npackage ");
    out.append(opts.package);
    out.append(";\n");
  }
}

template <typename U>
inline void append_proto_message(std::string& out,
                                 std::string_view message_name = {}) {
  using Meta = pb_meta<U>;
  out.append("\nmessage ");
  if (message_name.empty()) {
    out.append(refl::meta<U>::struct_name());
  }
  else {
    out.append(message_name);
  }
  out.append(" {\n");
  append_proto_fields<U>(out, std::make_index_sequence<Meta::refl_count>{});
  out.append("}\n");
}

template <typename U>
inline void collect_proto_message_deps(proto_emit_state& st);

template <typename T>
inline void collect_proto_type(proto_emit_state& st);

template <typename VariantT, size_t... As>
inline void collect_proto_variant_deps(proto_emit_state& st,
                                       std::index_sequence<As...>) {
  (collect_proto_type<std::variant_alternative_t<As, VariantT>>(st), ...);
}

template <typename T>
inline void collect_proto_type(proto_emit_state& st) {
  using U = std::remove_cvref_t<T>;
  if constexpr (optional_type<U>) {
    collect_proto_type<typename U::value_type>(st);
  }
  else if constexpr (smart_ptr_type<U>) {
    collect_proto_type<typename U::element_type>(st);
  }
  else if constexpr (variant_type<U>) {
    collect_proto_variant_deps<U>(
        st, std::make_index_sequence<std::variant_size_v<U>>{});
  }
  else if constexpr (std::same_as<U, std::monostate> || has_pb_custom<U> ||
                     pb_bytes_type<U> || is_pb_wrapper_v<U> ||
                     arithmetic_type<U> || bool_type<U> || string_like<U>) {
  }
  else if constexpr (pb_repeated_container<U>) {
    collect_proto_type<typename U::value_type>(st);
  }
  else if constexpr (map_container<U>) {
    collect_proto_type<typename U::mapped_type>(st);
  }
  else if constexpr (enum_type<U> && !std::same_as<U, std::byte>) {
    emit_proto_enum<U>(st);
  }
  else if constexpr (refl::reflectable<U>) {
    if (!st.mark_visited(proto_type_token<U>())) {
      return;
    }
    append_proto_message<U>(st.defs);
    collect_proto_message_deps<U>(st);
  }
}

template <typename U, size_t FieldIdx>
inline void collect_proto_field_dep(proto_emit_state& st) {
  using FI = typename refl::meta<U>::template field_info<FieldIdx>;
  if constexpr (!FI::template has_attr<unknown_fields_t>) {
    collect_proto_type<typename FI::value_type>(st);
  }
}

template <typename U, size_t... Is>
inline void collect_proto_message_deps_impl(proto_emit_state& st,
                                            std::index_sequence<Is...>) {
  (collect_proto_field_dep<U, Is>(st), ...);
}

template <typename U>
inline void collect_proto_message_deps(proto_emit_state& st) {
  collect_proto_message_deps_impl<U>(
      st, std::make_index_sequence<pb_meta<U>::refl_count>{});
}

template <typename T>
inline void emit_proto_root(std::string& out, proto_emit_state& st,
                            std::string_view message_name = {}) {
  using U = std::remove_cvref_t<T>;
  if (st.mark_visited(proto_type_token<U>())) {
    append_proto_message<U>(out, message_name);
  }
}

}  // namespace detail

template <typename T>
  requires refl::reflectable<T>
[[nodiscard]] inline std::string to_proto(std::string_view message_name = {},
                                          const proto_options& opts = {}) {
  std::string out;
  detail::append_proto_header(out, opts);

  detail::proto_emit_state st;
  detail::emit_proto_root<T>(out, st, message_name);

  if (opts.recursive) {
    detail::collect_proto_message_deps<std::remove_cvref_t<T>>(st);
    out.append(st.defs);
  }
  return out;
}

template <typename... Ts>
  requires(sizeof...(Ts) >= 1 && (refl::reflectable<Ts> && ...))
[[nodiscard]] inline std::string to_proto(const proto_options& opts) {
  std::string out;
  detail::append_proto_header(out, opts);

  detail::proto_emit_state st;
  (detail::emit_proto_root<Ts>(out, st), ...);

  if (opts.recursive) {
    (detail::collect_proto_message_deps<std::remove_cvref_t<Ts>>(st), ...);
    out.append(st.defs);
  }
  return out;
}

template <typename... Ts>
  requires(sizeof...(Ts) >= 2 && (refl::reflectable<Ts> && ...))
[[nodiscard]] inline std::string to_proto() {
  return to_proto<Ts...>(proto_options{});
}

}  // namespace iguana::pb
