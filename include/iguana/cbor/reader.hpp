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

#include "iguana/cbor/options.hpp"
#include "iguana/cbor/wire.hpp"
#include "iguana/cbor/writer.hpp"
#include "iguana/codec/codec.hpp"
#include "iguana/codec/cursor.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "iguana/reflect/attrs.hpp"
#include "iguana/reflect/enum_reflect.hpp"
#include "iguana/reflect/meta.hpp"

namespace iguana::cbor::detail {

template <bool AsBinary = false, typename T = int>
[[nodiscard]] expected<void, error> read_cbor_value(
    codec::binary_cursor& cur, T& val, const read_options& opts,
    uint32_t depth);

template <typename T, size_t I = 0>
consteval bool has_required_fields() {
  if constexpr (I < refl::meta<T>::count) {
    if constexpr (refl::meta<T>::template field_info<I>::is_required) {
      return true;
    }
    else {
      return has_required_fields<T, I + 1>();
    }
  }
  else {
    return false;
  }
}

template <typename T, size_t N, size_t I = 0>
[[nodiscard]] inline expected<void, error> check_required_fields(
    const std::array<bool, N>& seen, size_t obj_off) {
  if constexpr (I < refl::meta<T>::count) {
    if constexpr (refl::meta<T>::template field_info<I>::is_required) {
      if (!seen[I]) {
        return make_error(errc::missing_required_field, obj_off,
                          refl::meta<T>::template field_info<I>::name);
      }
    }
    return check_required_fields<T, N, I + 1>(seen, obj_off);
  }
  else {
    return {};
  }
}

template <size_t I, bool AsBinary, typename VariantT>
[[nodiscard]] inline expected<void, error> read_cbor_variant_alt(
    codec::binary_cursor& cur, VariantT& val, const std::byte* saved,
    const read_options& opts, uint32_t depth, bool& matched, error& last_err) {
  if constexpr (I < std::variant_size_v<VariantT>) {
    if (matched) return {};
    using alt_t = std::variant_alternative_t<I, VariantT>;
    if constexpr (std::same_as<alt_t, std::monostate>) {
      auto is_null = peek_is_null_or_undef(cur, opts.max_depth);
      if (is_null && *is_null) {
        (void)cur.read_u8();
        val.template emplace<I>();
        matched = true;
        return {};
      }
      cur.restore(saved);
    }
    else {
      alt_t cand{};
      auto r = read_cbor_value<AsBinary>(cur, cand, opts, depth);
      if (r) {
        val.template emplace<I>(std::move(cand));
        matched = true;
        return {};
      }
      last_err = std::move(r).error();
      cur.restore(saved);
    }
    return read_cbor_variant_alt<I + 1, AsBinary>(
        cur, val, saved, opts, depth, matched, last_err);
  }
  else {
    return {};
  }
}

template <size_t I, typename TupleT>
[[nodiscard]] inline expected<void, error> read_cbor_tuple_definite(
    codec::binary_cursor& cur, TupleT& tup, const read_options& opts,
    uint32_t depth) {
  if constexpr (I < std::tuple_size_v<TupleT>) {
    if (auto r = read_cbor_value<false>(cur, std::get<I>(tup), opts, depth);
        !r) {
      return r;
    }
    return read_cbor_tuple_definite<I + 1>(cur, tup, opts, depth);
  }
  else {
    return {};
  }
}

template <size_t I, typename TupleT>
[[nodiscard]] inline expected<void, error> read_cbor_tuple_indefinite(
    codec::binary_cursor& cur, TupleT& tup, const read_options& opts,
    uint32_t depth) {
  auto p = cur.peek_u8();
  if (!p) return unexpected<error>(p.error());
  if constexpr (I < std::tuple_size_v<TupleT>) {
    if (*p == 0xFFu) {
      return cur.make_err(
          errc::type_mismatch,
          "too few elements in indefinite CBOR array for tuple");
    }
    if (auto r = read_cbor_value<false>(cur, std::get<I>(tup), opts, depth);
        !r) {
      return r;
    }
    return read_cbor_tuple_indefinite<I + 1>(cur, tup, opts, depth);
  }
  else {
    if (*p != 0xFFu) {
      return cur.make_err(
          errc::type_mismatch,
          "too many elements in indefinite CBOR array for tuple");
    }
    (void)cur.read_u8();
    return {};
  }
}

[[nodiscard]] inline expected<void, error> read_cbor_bytes_exact(
    codec::binary_cursor& cur, uint32_t max_depth, std::byte* dst,
    size_t expected_len) noexcept {
  size_t written = 0;
  auto r = read_string_or_bytes(
      cur, 2u, max_depth, [&](std::string_view sv) {
        if (written <= expected_len && sv.size() <= expected_len - written &&
            !sv.empty()) {
          std::memcpy(dst + written, sv.data(), sv.size());
        }
        written += sv.size();
      });
  if (!r) return r;
  if (written != expected_len) {
    return cur.make_err(errc::type_mismatch,
                        "CBOR byte string length mismatch for fixed buffer");
  }
  return {};
}

[[nodiscard]] inline expected<std::string_view, error> read_text_key(
    codec::binary_cursor& cur, std::string& storage, uint32_t max_depth) {
  if (auto t = skip_semantic_tags(cur, max_depth); !t) {
    return unexpected<error>(t.error());
  }
  const size_t off = cur.offset();
  auto h_res = read_head(cur);
  if (!h_res) return unexpected<error>(h_res.error());
  if (h_res->major != 3u) {
    return make_error(errc::type_mismatch, off,
                      "expected CBOR text string map key");
  }
  if (!h_res->indefinite) {
    if (h_res->arg > static_cast<uint64_t>(cur.remaining())) {
      return make_error(errc::truncated_data, off,
                        "CBOR map key length exceeds remaining bytes");
    }
    return cur.read_sv(static_cast<size_t>(h_res->arg));
  }

  storage.clear();
  while (true) {
    auto next = cur.peek_u8();
    if (!next) return unexpected<error>(next.error());
    if (*next == 0xFFu) {
      (void)cur.read_u8();
      return std::string_view(storage);
    }
    const size_t chunk_off = cur.offset();
    auto chunk = read_head(cur);
    if (!chunk) return unexpected<error>(chunk.error());
    if (chunk->indefinite || chunk->major != 3u) {
      return make_error(errc::invalid_cbor_header, chunk_off,
                        "invalid chunk inside indefinite CBOR key");
    }
    if (chunk->arg > static_cast<uint64_t>(cur.remaining())) {
      return make_error(errc::truncated_data, chunk_off,
                        "CBOR key chunk exceeds remaining bytes");
    }
    auto sv = cur.read_sv(static_cast<size_t>(chunk->arg));
    if (!sv) return unexpected<error>(sv.error());
    storage.append(*sv);
  }
}

template <bool AsBinary, typename T>
[[nodiscard]] expected<void, error> read_cbor_value(
    codec::binary_cursor& cur, T& val, const read_options& opts,
    uint32_t depth) {
  if (depth > opts.max_depth) {
    return cur.make_err(errc::max_depth_exceeded,
                        "CBOR nesting exceeds max_depth");
  }
  if (auto t = skip_semantic_tags(cur, opts.max_depth); !t) {
    return t;
  }
  if (cur.eof()) {
    return cur.make_err(errc::truncated_data, "unexpected end of CBOR input");
  }

  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_reader<U, format, codec::binary_cursor,
                                         read_options>) {
    return codec::invoke_custom_reader<format>(val, cur, opts);
  }
  else if constexpr (std::same_as<U, std::nullptr_t>) {
    const size_t off = cur.offset();
    auto h_res = read_head(cur);
    if (!h_res) return unexpected<error>(h_res.error());
    if (h_res->major == 7u && (h_res->ai == 22u || h_res->ai == 23u)) {
      val = nullptr;
      return {};
    }
    return make_error(errc::type_mismatch, off, "expected CBOR null");
  }
  else if constexpr (bool_type<U>) {
    return read_bool_value(cur, val, opts.max_depth);
  }
  else if constexpr (std::same_as<U, char>) {
    std::string tmp;
    if (auto r = read_string_or_bytes(
            cur, 3u, opts.max_depth,
            [&](std::string_view sv) { tmp.append(sv); });
        !r) {
      return r;
    }
    if (tmp.size() != 1u) {
      return cur.make_err(errc::type_mismatch,
                          "expected 1-byte CBOR text string for char");
    }
    val = tmp[0];
    return {};
  }
  else if constexpr (integral_type<U>) {
    return read_int_checked(cur, val, opts.max_depth);
  }
  else if constexpr (floating_type<U>) {
    return read_float_value(cur, val, opts.max_depth);
  }
  else if constexpr (binary_bytes_type<U>) {
    if constexpr (span_type<U>) {
      if constexpr (std::same_as<typename U::element_type, const std::byte>) {
        auto sv = read_definite_sv(cur, 2u, opts.max_depth);
        if (!sv) return unexpected<error>(sv.error());
        val = U(reinterpret_cast<const std::byte*>(sv->data()), sv->size());
        return {};
      }
      else {
        return read_cbor_bytes_exact(cur, opts.max_depth, val.data(),
                                     val.size());
      }
    }
    else if constexpr (fixed_array_type<U>) {
      return read_cbor_bytes_exact(cur, opts.max_depth, std::data(val),
                                   std::size(val));
    }
    else {
      val.clear();
      return read_string_or_bytes(
          cur, 2u, opts.max_depth, [&](std::string_view sv) {
            const auto* first = reinterpret_cast<const std::byte*>(sv.data());
            val.insert(val.end(), first, first + sv.size());
          });
    }
  }
  else if constexpr (enum_type<U>) {
    auto p = cur.peek_u8();
    if (!p) return unexpected<error>(p.error());
    if ((*p >> 5) == 3u) {
      const size_t off = cur.offset();
      std::string name;
      if (auto r = read_string_or_bytes(
              cur, 3u, opts.max_depth,
              [&](std::string_view sv) { name.append(sv); });
          !r) {
        return r;
      }
      auto e = refl::name_to_enum<U>(name);
      if (!e) {
        return make_error(errc::invalid_argument, off,
                          "unknown enum string in CBOR");
      }
      val = *e;
      return {};
    }
    std::underlying_type_t<U> raw{};
    auto r = read_int_checked(cur, raw, opts.max_depth);
    if (!r) return r;
    val = static_cast<U>(raw);
    return {};
  }
  else if constexpr (string_like<U>) {
    constexpr uint8_t target_major = AsBinary ? 2u : 3u;
    if constexpr (std::same_as<U, std::string_view>) {
      auto sv = read_definite_sv(cur, target_major, opts.max_depth);
      if (!sv) return unexpected<error>(sv.error());
      val = *sv;
      return {};
    }
    else {
      val.clear();
      return read_string_or_bytes(cur, target_major, opts.max_depth,
                                  [&](std::string_view sv) { val.append(sv); });
    }
  }
  else if constexpr (optional_type<U>) {
    auto is_null = peek_is_null_or_undef(cur, opts.max_depth);
    if (!is_null) return unexpected<error>(is_null.error());
    if (*is_null) {
      (void)cur.read_u8();
      val.reset();
      return {};
    }
    if (!val.has_value()) val.emplace();
    return read_cbor_value<AsBinary>(cur, *val, opts, depth + 1);
  }
  else if constexpr (smart_ptr_type<U>) {
    auto is_null = peek_is_null_or_undef(cur, opts.max_depth);
    if (!is_null) return unexpected<error>(is_null.error());
    if (*is_null) {
      (void)cur.read_u8();
      val.reset();
      return {};
    }
    using elem_t = typename U::element_type;
    if (!val) {
      if constexpr (unique_ptr_type<U>) {
        val = std::make_unique<elem_t>();
      }
      else {
        val = std::make_shared<elem_t>();
      }
    }
    return read_cbor_value<AsBinary>(cur, *val, opts, depth + 1);
  }
  else if constexpr (variant_type<U>) {
    const size_t off = cur.offset();
    const auto* saved = cur.save();
    bool matched = false;
    error last_err{};
    auto r = read_cbor_variant_alt<0, AsBinary>(cur, val, saved, opts, depth,
                                                matched, last_err);
    if (!r) return r;
    if (!matched) {
      cur.restore(saved);
      return make_error(errc::type_mismatch, off,
                        last_err.code == errc::ok
                            ? std::string_view{
                                  "no variant alternative matched CBOR value"}
                            : std::string_view{last_err.message});
    }
    return {};
  }
  else if constexpr (sequence_container<U> || set_container<U>) {
    const size_t off = cur.offset();
    auto h_res = read_head(cur);
    if (!h_res) return unexpected<error>(h_res.error());
    if (h_res->major != 4u) {
      return make_error(errc::type_mismatch, off, "expected CBOR array");
    }
    val.clear();
    if (!h_res->indefinite) {
      if (h_res->arg > static_cast<uint64_t>(cur.remaining())) {
        return make_error(errc::truncated_data, off,
                          "CBOR array length exceeds remaining bytes");
      }
      if constexpr (requires { val.reserve(static_cast<size_t>(h_res->arg)); }) {
        val.reserve(static_cast<size_t>(h_res->arg));
      }
      for (uint64_t i = 0; i < h_res->arg; ++i) {
        typename U::value_type item{};
        if (auto r = read_cbor_value<AsBinary>(cur, item, opts, depth + 1); !r) {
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
    while (true) {
      auto next = cur.peek_u8();
      if (!next) return unexpected<error>(next.error());
      if (*next == 0xFFu) {
        (void)cur.read_u8();
        return {};
      }
      typename U::value_type item{};
      if (auto r = read_cbor_value<AsBinary>(cur, item, opts, depth + 1); !r) {
        return r;
      }
      if constexpr (sequence_container<U>) {
        val.push_back(std::move(item));
      }
      else {
        val.insert(std::move(item));
      }
    }
  }
  else if constexpr (fixed_array_type<U>) {
    const size_t off = cur.offset();
    auto h_res = read_head(cur);
    if (!h_res) return unexpected<error>(h_res.error());
    if (h_res->major != 4u) {
      return make_error(errc::type_mismatch, off, "expected CBOR array");
    }
    const size_t expected_sz = std::size(val);
    if (!h_res->indefinite) {
      if (h_res->arg != static_cast<uint64_t>(expected_sz)) {
        return make_error(errc::type_mismatch, off,
                          "CBOR array size does not match fixed array");
      }
      for (size_t i = 0; i < expected_sz; ++i) {
        if (auto r = read_cbor_value<AsBinary>(cur, val[i], opts, depth + 1);
            !r) {
          return r;
        }
      }
      return {};
    }
    for (size_t i = 0; i < expected_sz; ++i) {
      auto next = cur.peek_u8();
      if (!next) return unexpected<error>(next.error());
      if (*next == 0xFFu) {
        return cur.make_err(
            errc::type_mismatch,
            "too few elements in indefinite CBOR array for fixed array");
      }
      if (auto r = read_cbor_value<AsBinary>(cur, val[i], opts, depth + 1);
          !r) {
        return r;
      }
    }
    auto end_p = cur.peek_u8();
    if (!end_p) return unexpected<error>(end_p.error());
    if (*end_p != 0xFFu) {
      return cur.make_err(
          errc::type_mismatch,
          "too many elements in indefinite CBOR array for fixed array");
    }
    (void)cur.read_u8();
    return {};
  }
  else if constexpr (map_container<U>) {
    const size_t off = cur.offset();
    auto h_res = read_head(cur);
    if (!h_res) return unexpected<error>(h_res.error());
    if (h_res->major != 5u) {
      return make_error(errc::type_mismatch, off, "expected CBOR map");
    }
    val.clear();
    using key_t = typename U::key_type;
    using mapped_t = typename U::mapped_type;
    if (!h_res->indefinite) {
      if (h_res->arg > static_cast<uint64_t>(cur.remaining() / 2u)) {
        return make_error(errc::truncated_data, off,
                          "CBOR map count exceeds remaining bytes");
      }
      for (uint64_t i = 0; i < h_res->arg; ++i) {
        key_t k{};
        if (auto kr = read_cbor_value<false>(cur, k, opts, depth + 1); !kr) {
          return kr;
        }
        mapped_t v{};
        if (auto vr = read_cbor_value<AsBinary>(cur, v, opts, depth + 1); !vr) {
          return vr;
        }
        val.insert_or_assign(std::move(k), std::move(v));
      }
      return {};
    }
    while (true) {
      auto next = cur.peek_u8();
      if (!next) return unexpected<error>(next.error());
      if (*next == 0xFFu) {
        (void)cur.read_u8();
        return {};
      }
      key_t k{};
      if (auto kr = read_cbor_value<false>(cur, k, opts, depth + 1); !kr) {
        return kr;
      }
      mapped_t v{};
      if (auto vr = read_cbor_value<AsBinary>(cur, v, opts, depth + 1); !vr) {
        return vr;
      }
      val.insert_or_assign(std::move(k), std::move(v));
    }
  }
  else if constexpr (pair_type<U>) {
    const size_t off = cur.offset();
    auto h_res = read_head(cur);
    if (!h_res) return unexpected<error>(h_res.error());
    if (h_res->major != 4u) {
      return make_error(errc::type_mismatch, off, "expected CBOR array for pair");
    }
    if (!h_res->indefinite) {
      if (h_res->arg != 2u) {
        return make_error(errc::type_mismatch, off,
                          "expected 2-element CBOR array for pair");
      }
      if (auto r1 = read_cbor_value<false>(cur, val.first, opts, depth + 1);
          !r1) {
        return r1;
      }
      return read_cbor_value<false>(cur, val.second, opts, depth + 1);
    }
    auto p1 = cur.peek_u8();
    if (!p1) return unexpected<error>(p1.error());
    if (*p1 == 0xFFu) {
      return cur.make_err(errc::type_mismatch,
                          "too few elements in indefinite CBOR array for pair");
    }
    if (auto r1 = read_cbor_value<false>(cur, val.first, opts, depth + 1);
        !r1) {
      return r1;
    }
    auto p2 = cur.peek_u8();
    if (!p2) return unexpected<error>(p2.error());
    if (*p2 == 0xFFu) {
      return cur.make_err(errc::type_mismatch,
                          "too few elements in indefinite CBOR array for pair");
    }
    if (auto r2 = read_cbor_value<false>(cur, val.second, opts, depth + 1);
        !r2) {
      return r2;
    }
    auto p3 = cur.peek_u8();
    if (!p3) return unexpected<error>(p3.error());
    if (*p3 != 0xFFu) {
      return cur.make_err(
          errc::type_mismatch,
          "too many elements in indefinite CBOR array for pair");
    }
    (void)cur.read_u8();
    return {};
  }
  else if constexpr (tuple_type<U>) {
    constexpr size_t N = std::tuple_size_v<U>;
    const size_t off = cur.offset();
    auto h_res = read_head(cur);
    if (!h_res) return unexpected<error>(h_res.error());
    if (h_res->major != 4u) {
      return make_error(errc::type_mismatch, off,
                        "expected CBOR array for tuple");
    }
    if (!h_res->indefinite) {
      if (h_res->arg != static_cast<uint64_t>(N)) {
        return make_error(errc::type_mismatch, off,
                          "CBOR array size mismatch for tuple");
      }
      return read_cbor_tuple_definite<0>(cur, val, opts, depth + 1);
    }
    return read_cbor_tuple_indefinite<0>(cur, val, opts, depth + 1);
  }
  else if constexpr (refl::reflectable<U>) {
    constexpr size_t N = refl::meta<U>::count;
    const size_t obj_off = cur.offset();
    if (opts.struct_as_array) {
      auto h_res = read_head(cur);
      if (!h_res) return unexpected<error>(h_res.error());
      if (h_res->major != 4u) {
        return make_error(errc::type_mismatch, obj_off,
                          "expected CBOR array for struct");
      }
      if (!h_res->indefinite) {
        if (h_res->arg != static_cast<uint64_t>(N)) {
          return make_error(errc::type_mismatch, obj_off,
                            "CBOR array size mismatch for struct");
        }
        return refl::for_each_field(
            val, [&](auto& field, auto info) -> expected<void, error> {
              constexpr bool is_bin =
                  decltype(info)::template has_attr<refl::binary_t>;
              return read_cbor_value<is_bin>(cur, field, opts, depth + 1);
            });
      }
      auto fr = refl::for_each_field(
          val, [&](auto& field, auto info) -> expected<void, error> {
            auto p = cur.peek_u8();
            if (!p) return unexpected<error>(p.error());
            if (*p == 0xFFu) {
              return cur.make_err(
                  errc::type_mismatch,
                  "too few elements in indefinite CBOR array for struct");
            }
            constexpr bool is_bin =
                decltype(info)::template has_attr<refl::binary_t>;
            return read_cbor_value<is_bin>(cur, field, opts, depth + 1);
          });
      if (!fr) return fr;
      auto end_p = cur.peek_u8();
      if (!end_p) return unexpected<error>(end_p.error());
      if (*end_p != 0xFFu) {
        return cur.make_err(
            errc::type_mismatch,
            "too many elements in indefinite CBOR array for struct");
      }
      (void)cur.read_u8();
      return {};
    }
    else {
      auto h_res = read_head(cur);
      if (!h_res) return unexpected<error>(h_res.error());
      if (h_res->major != 5u) {
        return make_error(errc::type_mismatch, obj_off,
                          "expected CBOR map for struct");
      }
      if (!h_res->indefinite &&
          h_res->arg > static_cast<uint64_t>(cur.remaining() / 2u)) {
        return make_error(errc::truncated_data, obj_off,
                          "CBOR map count exceeds remaining bytes");
      }

      constexpr bool has_req = has_required_fields<U>();
      std::array<bool, (N > 0 ? N : 1)> seen{};
      size_t hint_idx = 0;
      std::string key_storage;

      auto handle_entry = [&](uint64_t) -> expected<void, error> {
        const size_t key_off = cur.offset();
        auto ksv = read_text_key(cur, key_storage, opts.max_depth);
        if (!ksv) return unexpected<error>(ksv.error());

        if constexpr (N == 0) {
          if (!opts.allow_unknown_fields) {
            return make_error(errc::unknown_field, key_off,
                              "unknown field in CBOR");
          }
          return skip_value(cur, opts.max_depth, depth + 1);
        }
        else {
          auto dr = refl::dispatch_by_name_with_hint(
              val, *ksv, hint_idx,
              [&](auto& field, auto info) -> expected<void, error> {
                if constexpr (has_req) {
                  seen[decltype(info)::index] = true;
                }
                constexpr bool is_bin =
                    decltype(info)::template has_attr<refl::binary_t>;
                return read_cbor_value<is_bin>(cur, field, opts, depth + 1);
              });
          if (!dr) return unexpected<error>(std::move(dr).error());
          if (!*dr) {
            if (!opts.allow_unknown_fields) {
              return make_error(errc::unknown_field, key_off,
                                "unknown field in CBOR");
            }
            return skip_value(cur, opts.max_depth, depth + 1);
          }
          return {};
        }
      };

      if (!h_res->indefinite) {
        for (uint64_t i = 0; i < h_res->arg; ++i) {
          if (auto er = handle_entry(i); !er) return er;
        }
      }
      else {
        uint64_t i = 0;
        while (true) {
          auto next = cur.peek_u8();
          if (!next) return unexpected<error>(next.error());
          if (*next == 0xFFu) {
            (void)cur.read_u8();
            break;
          }
          if (auto er = handle_entry(i++); !er) return er;
        }
      }

      if constexpr (has_req) {
        if (auto rq = check_required_fields<U>(seen, obj_off); !rq) return rq;
      }
      return {};
    }
  }
  else {
    static_assert(sizeof(U) == 0, "type is not deserializable from CBOR");
    return cur.make_err(errc::unsupported_type,
                        "type is not deserializable from CBOR");
  }
}

}  // namespace iguana::cbor::detail
