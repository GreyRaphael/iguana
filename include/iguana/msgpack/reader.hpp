#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#include "iguana/codec/codec.hpp"
#include "iguana/codec/cursor.hpp"
#include "iguana/core/attrs.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/msgpack/options.hpp"
#include "iguana/msgpack/wire.hpp"
#include "iguana/msgpack/writer.hpp"
#include "refl/attrs.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"

namespace iguana::msgpack::detail {

template <bool AsBinary = false, typename T = int>
[[nodiscard]] expected<void, error> read_msgpack_value(
    codec::binary_cursor& cur, T& val, const read_options& opts,
    uint32_t depth);

template <bool AsBinary, typename T>
[[nodiscard]] expected<void, error> read_msgpack_value(
    codec::binary_cursor& cur, T& val, const read_options& opts,
    uint32_t depth) {
  if (depth > opts.max_depth) {
    return cur.make_err(errc::max_depth_exceeded,
                        "MessagePack nesting exceeds max_depth");
  }
  if (cur.eof()) {
    return cur.make_err(errc::truncated_data,
                        "unexpected end of MessagePack input");
  }

  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_reader<U, format, codec::binary_cursor,
                                         read_options>) {
    return codec::invoke_custom_reader<format>(val, cur, opts);
  }
  else if constexpr (std::same_as<U, std::nullptr_t>) {
    const std::byte* p = cur.cur();
    const uint8_t b = std::to_integer<uint8_t>(*p);
    if (b == 0xC0u) {
      cur.restore(p + 1);
      val = nullptr;
      return {};
    }
    const size_t off = cur.offset();
    cur.restore(p + 1);
    if (b == 0xC1u) {
      return make_error(errc::invalid_msgpack_type, off,
                        "unused MessagePack format byte 0xC1");
    }
    return make_error(errc::type_mismatch, off, "expected MessagePack nil");
  }
  else if constexpr (bool_type<U>) {
    const std::byte* p = cur.cur();
    const uint8_t b = std::to_integer<uint8_t>(*p);
    if (b == 0xC3u) {
      cur.restore(p + 1);
      val = true;
      return {};
    }
    if (b == 0xC2u) {
      cur.restore(p + 1);
      val = false;
      return {};
    }
    const size_t off = cur.offset();
    cur.restore(p + 1);
    if (b == 0xC1u) {
      return make_error(errc::invalid_msgpack_type, off,
                        "unused MessagePack format byte 0xC1");
    }
    return make_error(errc::type_mismatch, off, "expected MessagePack boolean");
  }
  else if constexpr (std::same_as<U, char>) {
    auto len_res = read_str_len(cur);
    if (!len_res) return unexpected<error>(len_res.error());
    if (*len_res != 1) {
      return cur.make_err(errc::type_mismatch,
                          "expected 1-byte MessagePack string for char");
    }
    auto sv_res = cur.read_sv(1);
    if (!sv_res) return unexpected<error>(sv_res.error());
    val = (*sv_res)[0];
    return {};
  }
  else if constexpr (integral_type<U>) {
    return read_int_checked(cur, val);
  }
  else if constexpr (floating_type<U>) {
    return read_float_value(cur, val);
  }
  else if constexpr (enum_type<U>) {
    auto p_res = cur.peek_u8();
    if (!p_res) return unexpected<error>(p_res.error());
    const uint8_t b = *p_res;
    if ((b & 0xE0u) == 0xA0u || b == 0xD9u || b == 0xDAu || b == 0xDBu) {
      const size_t off = cur.offset();
      auto len_res = read_str_len(cur);
      if (!len_res) return unexpected<error>(len_res.error());
      auto sv_res = cur.read_sv(*len_res);
      if (!sv_res) return unexpected<error>(sv_res.error());
      auto e = refl::name_to_enum<U>(*sv_res);
      if (!e) {
        return make_error(errc::invalid_argument, off,
                          "unknown enum string in MessagePack");
      }
      val = *e;
      return {};
    }
    std::underlying_type_t<U> raw{};
    auto r = read_int_checked(cur, raw);
    if (!r) return r;
    val = static_cast<U>(raw);
    return {};
  }
  else if constexpr (binary_bytes_type<U>) {
    auto len_res = read_bin_len(cur);
    if (!len_res) return unexpected<error>(len_res.error());
    auto sp_res = cur.read_span(*len_res);
    if (!sp_res) return unexpected<error>(sp_res.error());
    if constexpr (span_type<U>) {
      if constexpr (std::same_as<typename U::element_type, const std::byte>) {
        if constexpr (U::extent != std::dynamic_extent) {
          if (sp_res->size() != U::extent) {
            return cur.make_err(
                errc::type_mismatch,
                "MessagePack binary length mismatch for fixed span");
          }
          val = U(sp_res->data(), U::extent);
        }
        else {
          val = *sp_res;
        }
        return {};
      }
      else {
        if (val.size() != sp_res->size()) {
          return cur.make_err(errc::type_mismatch,
                              "MessagePack binary length mismatch for span");
        }
        if (!sp_res->empty()) {
          std::memcpy(val.data(), sp_res->data(), sp_res->size());
        }
        return {};
      }
    }
    else if constexpr (fixed_array_type<U>) {
      if (std::size(val) != sp_res->size()) {
        return cur.make_err(
            errc::type_mismatch,
            "MessagePack binary length does not match fixed byte array");
      }
      if (!sp_res->empty()) {
        std::memcpy(std::data(val), sp_res->data(), sp_res->size());
      }
      return {};
    }
    else {
      val.assign(sp_res->begin(), sp_res->end());
      return {};
    }
  }
  else if constexpr (string_like<U>) {
    const std::byte* p = cur.cur();
    const std::byte* const end = cur.end();
    if constexpr (!AsBinary) {
      const uint8_t b = std::to_integer<uint8_t>(*p);
      if ((b & 0xE0u) == 0xA0u) [[likely]] {
        const size_t len = static_cast<size_t>(b & 0x1Fu);
        if (static_cast<size_t>(end - (p + 1)) >= len) [[likely]] {
          const std::string_view sv(reinterpret_cast<const char*>(p + 1), len);
          cur.restore(p + 1 + len);
          if constexpr (string_view_type<U>) {
            val = sv;
          }
          else {
            val.assign(sv);
          }
          return {};
        }
      }
    }
    auto len_res = [&]() noexcept {
      if constexpr (AsBinary) {
        return read_bin_len(cur);
      }
      else {
        return read_str_len(cur);
      }
    }();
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
    auto p_res = cur.peek_u8();
    if (!p_res) return unexpected<error>(p_res.error());
    if (*p_res == 0xC0u) {
      (void)cur.read_u8();
      val.reset();
      return {};
    }
    if (!val.has_value()) val.emplace();
    return read_msgpack_value<AsBinary>(cur, *val, opts, depth);
  }
  else if constexpr (unique_ptr_type<U>) {
    auto p_res = cur.peek_u8();
    if (!p_res) return unexpected<error>(p_res.error());
    if (*p_res == 0xC0u) {
      (void)cur.read_u8();
      val.reset();
      return {};
    }
    if (!val) val = std::make_unique<typename U::element_type>();
    return read_msgpack_value<AsBinary>(cur, *val, opts, depth);
  }
  else if constexpr (shared_ptr_type<U>) {
    auto p_res = cur.peek_u8();
    if (!p_res) return unexpected<error>(p_res.error());
    if (*p_res == 0xC0u) {
      (void)cur.read_u8();
      val.reset();
      return {};
    }
    if (!val) val = std::make_shared<typename U::element_type>();
    return read_msgpack_value<AsBinary>(cur, *val, opts, depth);
  }
  else if constexpr (variant_type<U>) {
    const std::byte* saved = cur.save();
    const size_t off = cur.offset();
    constexpr size_t N = std::variant_size_v<U>;
    bool matched = false;
    error fatal_err{};
    auto is_fatal = [](errc c) noexcept {
      return c == errc::max_depth_exceeded || c == errc::truncated_data ||
             c == errc::invalid_msgpack_type;
    };
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto try_alt = [&](auto idx_c) -> bool {
        if (matched || fatal_err.code != errc::ok) return true;
        constexpr size_t I = decltype(idx_c)::value;
        using alt_t = std::variant_alternative_t<I, U>;
        cur.restore(saved);
        if constexpr (std::same_as<alt_t, std::monostate>) {
          auto p = cur.peek_u8();
          if (!p) {
            if (is_fatal(p.error().code)) {
              fatal_err = std::move(p).error();
              return true;
            }
            return false;
          }
          if (*p == 0xC1u) {
            fatal_err = error{errc::invalid_msgpack_type, cur.offset(),
                              "unused MessagePack format byte 0xC1"};
            return true;
          }
          if (*p == 0xC0u) {
            (void)cur.read_u8();
            val.template emplace<I>();
            matched = true;
            return true;
          }
          return false;
        }
        else {
          alt_t cand{};
          auto r = read_msgpack_value<AsBinary>(cur, cand, opts, depth);
          if (r.has_value()) {
            val.template emplace<I>(std::move(cand));
            matched = true;
            return true;
          }
          if (is_fatal(r.error().code)) {
            fatal_err = std::move(r).error();
            return true;
          }
          return false;
        }
      };
      (try_alt(std::integral_constant<size_t, Is>{}) || ...);
    }(std::make_index_sequence<N>{});

    if (fatal_err.code != errc::ok) {
      return unexpected<error>(std::move(fatal_err));
    }
    if (!matched) {
      cur.restore(saved);
      return make_error(errc::type_mismatch, off,
                        "no variant alternative matched MessagePack value");
    }
    return {};
  }
  else if constexpr (sequence_container<U> || set_container<U>) {
    auto len_res = read_array_len(cur);
    if (!len_res) return unexpected<error>(len_res.error());
    val.clear();
    if constexpr (requires { val.reserve(*len_res); }) {
      constexpr size_t kMaxInitBytes = 64u * 1024u;
      constexpr size_t kElemSize = sizeof(typename U::value_type) > 0
                                       ? sizeof(typename U::value_type)
                                       : 1u;
      const size_t max_init =
          (kMaxInitBytes / kElemSize) > 0 ? (kMaxInitBytes / kElemSize) : 1u;
      const size_t target = *len_res;
      val.reserve(target < max_init ? target : max_init);
    }
    for (size_t i = 0; i < *len_res; ++i) {
      typename U::value_type item{};
      if (auto r = read_msgpack_value<AsBinary>(cur, item, opts, depth + 1);
          !r) {
        return r;
      }
      if constexpr (sequence_container<U>) {
        val.push_back(std::move(item));
      }
      else {
        val.insert(std::move(item));
      }
    }
    return {};
  }
  else if constexpr (fixed_array_type<U>) {
    auto len_res = read_array_len(cur);
    if (!len_res) return unexpected<error>(len_res.error());
    if (*len_res != std::size(val)) {
      return cur.make_err(errc::type_mismatch,
                          "MessagePack array size does not match fixed array");
    }
    for (size_t i = 0; i < *len_res; ++i) {
      if (auto r = read_msgpack_value<AsBinary>(cur, val[i], opts, depth + 1);
          !r) {
        return r;
      }
    }
    return {};
  }
  else if constexpr (map_container<U>) {
    auto len_res = read_map_len(cur);
    if (!len_res) return unexpected<error>(len_res.error());
    val.clear();
    using key_t = typename U::key_type;
    using mapped_t = typename U::mapped_type;
    for (size_t i = 0; i < *len_res; ++i) {
      key_t k{};
      if (auto kr = read_msgpack_value<false>(cur, k, opts, depth + 1); !kr) {
        return kr;
      }
      mapped_t v{};
      if (auto vr = read_msgpack_value<AsBinary>(cur, v, opts, depth + 1);
          !vr) {
        return vr;
      }
      val.insert_or_assign(std::move(k), std::move(v));
    }
    return {};
  }
  else if constexpr (pair_type<U>) {
    auto len_res = read_array_len(cur);
    if (!len_res) return unexpected<error>(len_res.error());
    if (*len_res != 2) {
      return cur.make_err(errc::type_mismatch,
                          "expected 2-element MessagePack array for pair");
    }
    if (auto r1 = read_msgpack_value<false>(cur, val.first, opts, depth + 1);
        !r1) {
      return r1;
    }
    return read_msgpack_value<false>(cur, val.second, opts, depth + 1);
  }
  else if constexpr (tuple_type<U>) {
    constexpr size_t N = std::tuple_size_v<U>;
    auto len_res = read_array_len(cur);
    if (!len_res) return unexpected<error>(len_res.error());
    if (*len_res != N) {
      return cur.make_err(errc::type_mismatch,
                          "MessagePack array size mismatch for tuple");
    }
    expected<void, error> status{};
    [&]<size_t... Is>(std::index_sequence<Is...>) {
      auto step = [&](auto idx_c) -> bool {
        constexpr size_t I = decltype(idx_c)::value;
        auto r =
            read_msgpack_value<false>(cur, std::get<I>(val), opts, depth + 1);
        if (!r) {
          status = std::move(r);
          return false;
        }
        return true;
      };
      (step(std::integral_constant<size_t, Is>{}) && ...);
    }(std::make_index_sequence<N>{});
    return status;
  }
  else if constexpr (refl::reflectable<U>) {
    constexpr size_t N = refl::meta<U>::count;
    if (opts.struct_as_array) {
      auto len_res = read_array_len(cur);
      if (!len_res) return unexpected<error>(len_res.error());
      if (*len_res != N) {
        return cur.make_err(errc::type_mismatch,
                            "MessagePack array size mismatch for struct");
      }
      return refl::for_each_field(
          val, [&](auto& field, auto info) -> expected<void, error> {
            constexpr bool is_bin =
                decltype(info)::template has_attr<iguana::binary_t>;
            return read_msgpack_value<is_bin>(cur, field, opts, depth + 1);
          });
    }
    else {
      [[maybe_unused]] const size_t obj_off = cur.offset();
      auto len_res = read_map_len(cur);
      if (!len_res) return unexpected<error>(len_res.error());

      constexpr bool has_req = [&]<size_t... Is>(std::index_sequence<Is...>) {
        return (false || ... ||
                refl::meta<U>::template field_info<Is>::is_required);
      }(std::make_index_sequence<N>{});
      std::array<bool, (N > 0 ? N : 1)> seen{};
      size_t hint_idx = 0;

      for (size_t i = 0; i < *len_res; ++i) {
        const size_t key_off = cur.offset();
        const std::byte* kp = cur.cur();
        const std::byte* const kend = cur.end();
        std::string_view ksv{};
        if (kp < kend && (std::to_integer<uint8_t>(*kp) & 0xE0u) == 0xA0u &&
            static_cast<size_t>(kend - (kp + 1)) >=
                static_cast<size_t>(std::to_integer<uint8_t>(*kp) & 0x1Fu))
            [[likely]] {
          const size_t klen =
              static_cast<size_t>(std::to_integer<uint8_t>(*kp) & 0x1Fu);
          ksv = std::string_view(reinterpret_cast<const char*>(kp + 1), klen);
          cur.restore(kp + 1 + klen);
        }
        else {
          auto klen = read_str_len(cur);
          if (!klen) return unexpected<error>(klen.error());
          auto ksv_res = cur.read_sv(*klen);
          if (!ksv_res) return unexpected<error>(ksv_res.error());
          ksv = *ksv_res;
        }

        if constexpr (N == 0) {
          if (!opts.allow_unknown_fields) {
            return make_error(errc::unknown_field, key_off,
                              "unknown field in MessagePack");
          }
          if (auto sk = skip_value(cur, depth + 1, opts.max_depth); !sk) {
            return sk;
          }
        }
        else {
          auto dr = refl::dispatch_by_name_with_hint(
              val, ksv, hint_idx,
              [&](auto& field, auto info) -> expected<void, error> {
                if constexpr (has_req) {
                  seen[decltype(info)::index] = true;
                }
                constexpr bool is_bin =
                    decltype(info)::template has_attr<iguana::binary_t>;
                return read_msgpack_value<is_bin>(cur, field, opts, depth + 1);
              });
          if (!dr) return unexpected<error>(std::move(dr).error());
          if (!*dr) {
            if (!opts.allow_unknown_fields) {
              return make_error(errc::unknown_field, key_off,
                                "unknown field in MessagePack");
            }
            if (auto sk = skip_value(cur, depth + 1, opts.max_depth); !sk) {
              return sk;
            }
          }
        }
      }

      if constexpr (has_req) {
        expected<void, error> req_status{};
        [&]<size_t... Is>(std::index_sequence<Is...>) {
          auto chk = [&](auto idx_c) -> bool {
            constexpr size_t I = decltype(idx_c)::value;
            if constexpr (refl::meta<U>::template field_info<I>::is_required) {
              if (!seen[I]) {
                req_status = make_error(
                    errc::missing_required_field, obj_off,
                    refl::meta<U>::template field_info<I>::name);
                return false;
              }
            }
            return true;
          };
          (chk(std::integral_constant<size_t, Is>{}) && ...);
        }(std::make_index_sequence<N>{});
        if (!req_status) return req_status;
      }
      return {};
    }
  }
  else {
    static_assert(sizeof(U) == 0,
                  "type is not deserializable from MessagePack");
    return cur.make_err(errc::unsupported_type,
                        "type is not deserializable from MessagePack");
  }
}

}  // namespace iguana::msgpack::detail
