#pragma once

#include <charconv>
#include <concepts>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

#include "iguana/core/concepts.hpp"
#include "iguana/pb/schema.hpp"
#include "refl/meta.hpp"

namespace iguana::pb {

namespace detail {

inline void append_u32(std::string& out, uint32_t v) {
  char buf[16];
  auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), v);
  (void)ec;
  out.append(buf, static_cast<size_t>(ptr - buf));
}

[[nodiscard]] inline std::string_view short_type_name(
    std::string_view full) noexcept {
  const auto pos = full.rfind("::");
  return (pos == std::string_view::npos) ? full : full.substr(pos + 2);
}

template <typename T, encoding_mode Mode>
[[nodiscard]] std::string proto_scalar_type() {
  using U = std::remove_cvref_t<T>;
  if constexpr (std::same_as<U, sint32>) {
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
    return std::string(short_type_name(refl::type_name<U>()));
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
      else if constexpr (sequence_container<FT>) {
        out.append("repeated ");
        out.append(proto_scalar_type<typename FT::value_type, mode>());
      }
      else if constexpr (map_container<FT>) {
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

}  // namespace detail

template <typename T>
  requires refl::reflectable<T>
[[nodiscard]] inline std::string to_proto(std::string_view message_name = {}) {
  using U = std::remove_cvref_t<T>;
  using Meta = detail::pb_meta<U>;

  std::string out = "syntax = \"proto3\";\n\nmessage ";
  if (message_name.empty()) {
    out.append(detail::short_type_name(refl::type_name<U>()));
  }
  else {
    out.append(message_name);
  }
  out.append(" {\n");

  detail::append_proto_fields<U>(
      out, std::make_index_sequence<Meta::refl_count>{});

  out.append("}\n");
  return out;
}

}  // namespace iguana::pb
