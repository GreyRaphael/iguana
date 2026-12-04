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
#include "iguana/core/attrs.hpp"
#include "iguana/core/concepts.hpp"
#include "iguana/core/config.hpp"
#include "iguana/core/error.hpp"
#include "iguana/core/expected.hpp"
#include "refl/attrs.hpp"
#include "refl/enum_reflect.hpp"
#include "refl/meta.hpp"

namespace iguana::cbor::detail {

template <bool AsBinary = false, typename T = int>
[[nodiscard]] expected<void, error> read_cbor_value_impl(
    codec::binary_cursor& cur, T& val, const read_options& opts, uint32_t depth,
    std::string& key_storage);

template <bool AsBinary = false, typename T = int>
[[nodiscard]] inline expected<void, error> read_cbor_value(
    codec::binary_cursor& cur, T& val, const read_options& opts,
    uint32_t depth) {
  std::string key_storage;
  return read_cbor_value_impl<AsBinary>(cur, val, opts, depth, key_storage);
}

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

[[nodiscard]] constexpr bool is_fatal_cbor_variant_err(errc c) noexcept {
  return c == errc::max_depth_exceeded || c == errc::truncated_data ||
         c == errc::invalid_cbor_header || c == errc::invalid_cbor_break;
}

template <size_t I, bool AsBinary, typename VariantT>
[[nodiscard]] inline expected<void, error> read_cbor_variant_alt(
    codec::binary_cursor& cur, VariantT& val, const std::byte* saved,
    const read_options& opts, uint32_t depth, bool& matched, error& last_err,
    std::string& key_storage) {
  if constexpr (I < std::variant_size_v<VariantT>) {
    if (matched) return {};
    using alt_t = std::variant_alternative_t<I, VariantT>;
    if constexpr (std::same_as<alt_t, std::monostate>) {
      auto is_null = peek_is_null_or_undef(cur, opts.max_depth);
      if (!is_null) {
        if (is_fatal_cbor_variant_err(is_null.error().code)) {
          return unexpected<error>(std::move(is_null).error());
        }
        last_err = std::move(is_null).error();
        cur.restore(saved);
      }
      else if (*is_null) {
        (void)cur.read_u8();
        val.template emplace<I>();
        matched = true;
        return {};
      }
      else {
        cur.restore(saved);
      }
    }
    else {
      alt_t cand{};
      auto r = read_cbor_value_impl<AsBinary>(cur, cand, opts, depth,
                                              key_storage);
      if (r) {
        val.template emplace<I>(std::move(cand));
        matched = true;
        return {};
      }
      if (is_fatal_cbor_variant_err(r.error().code)) {
        return r;
      }
      last_err = std::move(r).error();
      cur.restore(saved);
    }
    return read_cbor_variant_alt<I + 1, AsBinary>(
        cur, val, saved, opts, depth, matched, last_err, key_storage);
  }
  else {
    return {};
  }
}

template <size_t I, typename TupleT>
[[nodiscard]] inline expected<void, error> read_cbor_tuple_definite(
    codec::binary_cursor& cur, TupleT& tup, const read_options& opts,
    uint32_t depth, std::string& key_storage) {
  if constexpr (I < std::tuple_size_v<TupleT>) {
    if (auto r = read_cbor_value_impl<false>(cur, std::get<I>(tup), opts, depth,
                                             key_storage);
        !r) {
      return r;
    }
    return read_cbor_tuple_definite<I + 1>(cur, tup, opts, depth, key_storage);
  }
  else {
    return {};
  }
}

template <size_t I, typename TupleT>
[[nodiscard]] inline expected<void, error> read_cbor_tuple_indefinite(
    codec::binary_cursor& cur, TupleT& tup, const read_options& opts,
    uint32_t depth, std::string& key_storage) {
  auto p = cur.peek_u8();
  if (!p) return unexpected<error>(p.error());
  if constexpr (I < std::tuple_size_v<TupleT>) {
    if (*p == 0xFFu) {
      return cur.make_err(
          errc::type_mismatch,
          "too few elements in indefinite CBOR array for tuple");
    }
    if (auto r = read_cbor_value_impl<false>(cur, std::get<I>(tup), opts, depth,
                                             key_storage);
        !r) {
      return r;
    }
    return read_cbor_tuple_indefinite<I + 1>(cur, tup, opts, depth,
                                             key_storage);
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

[[nodiscard]] IGUANA_FORCE_INLINE bool try_read_text_key(
    codec::binary_cursor& cur, std::string& storage, uint32_t max_depth,
    std::string_view& out, error& err_out) {
  const std::byte* p = cur.cur();
  const std::byte* const end = cur.end();
  if (p < end) [[likely]] {
    const uint8_t ib = std::to_integer<uint8_t>(*p);
    if ((ib >> 5) == 3u) [[likely]] {
      const uint8_t ai = ib & 0x1Fu;
      if (ai <= 23u) [[likely]] {
        const size_t len = ai;
        if (static_cast<size_t>(end - (p + 1)) >= len) [[likely]] {
          out = std::string_view(reinterpret_cast<const char*>(p + 1), len);
          cur.restore(p + 1 + len);
          return true;
        }
      }
      else if (ai == 24u && static_cast<size_t>(end - p) >= 2u) {
        const size_t len = std::to_integer<uint8_t>(p[1]);
        if (static_cast<size_t>(end - (p + 2)) >= len) [[likely]] {
          out = std::string_view(reinterpret_cast<const char*>(p + 2), len);
          cur.restore(p + 2 + len);
          return true;
        }
      }
    }
  }

  const std::byte* err_pos = p;
  errc ec{};
  std::string_view msg{};
  if (!try_skip_semantic_tags(p, end, max_depth, ec, err_pos, msg)) {
    cur.restore(p);
    err_out = error{ec, static_cast<size_t>(err_pos - cur.begin()), msg};
    return false;
  }
  const std::byte* start = p;
  cbor_head h{};
  if (!try_read_head(p, end, h, ec, err_pos, msg)) {
    cur.restore(p);
    err_out = error{ec, static_cast<size_t>(err_pos - cur.begin()), msg};
    return false;
  }
  if (h.major != 3u) {
    cur.restore(p);
    err_out = error{errc::type_mismatch,
                    static_cast<size_t>(start - cur.begin()),
                    "expected CBOR text string map key"};
    return false;
  }
  if (!h.indefinite) {
    if (h.arg > static_cast<uint64_t>(end - p)) {
      cur.restore(p);
      err_out = error{errc::truncated_data,
                      static_cast<size_t>(start - cur.begin()),
                      "CBOR map key length exceeds remaining bytes"};
      return false;
    }
    const size_t len = static_cast<size_t>(h.arg);
    out = std::string_view(reinterpret_cast<const char*>(p), len);
    cur.restore(p + len);
    return true;
  }
  cur.restore(p);

  storage.clear();
  while (true) {
    auto next = cur.peek_u8();
    if (!next) {
      err_out = next.error();
      return false;
    }
    if (*next == 0xFFu) {
      (void)cur.read_u8();
      out = std::string_view(storage);
      return true;
    }
    const size_t chunk_off = cur.offset();
    auto chunk = read_head(cur);
    if (!chunk) {
      err_out = chunk.error();
      return false;
    }
    if (chunk->indefinite || chunk->major != 3u) {
      err_out = error{errc::invalid_cbor_header, chunk_off,
                      "invalid chunk inside indefinite CBOR key"};
      return false;
    }
    if (chunk->arg > static_cast<uint64_t>(cur.remaining())) {
      err_out = error{errc::truncated_data, chunk_off,
                      "CBOR key chunk exceeds remaining bytes"};
      return false;
    }
    auto sv = cur.read_sv(static_cast<size_t>(chunk->arg));
    if (!sv) {
      err_out = sv.error();
      return false;
    }
    storage.append(*sv);
  }
}

[[nodiscard]] inline expected<std::string_view, error> read_text_key(
    codec::binary_cursor& cur, std::string& storage, uint32_t max_depth) {
  std::string_view out{};
  error err{};
  if (!try_read_text_key(cur, storage, max_depth, out, err)) [[unlikely]] {
    return unexpected<error>(err);
  }
  return out;
}

template <bool AsBinary, typename T>
[[nodiscard]] expected<void, error> read_cbor_value_impl(
    codec::binary_cursor& cur, T& val, const read_options& opts, uint32_t depth,
    std::string& key_storage) {
  if (depth > opts.max_depth) [[unlikely]] {
    return cur.make_err(errc::max_depth_exceeded,
                        "CBOR nesting exceeds max_depth");
  }
  if (cur.eof()) [[unlikely]] {
    return cur.make_err(errc::truncated_data, "unexpected end of CBOR input");
  }

  using U = std::remove_cvref_t<T>;

  if constexpr (codec::has_custom_reader<U, format, codec::binary_cursor,
                                         read_options>) {
    return codec::invoke_custom_reader<format>(val, cur, opts);
  }
  else {
  {
    const std::byte* p = cur.cur();
    const std::byte* err_pos = p;
    errc ec{};
    std::string_view msg{};
    if (!try_skip_semantic_tags(p, cur.end(), opts.max_depth, ec, err_pos, msg))
        [[unlikely]] {
      cur.restore(p);
      return make_error(ec, static_cast<size_t>(err_pos - cur.begin()), msg);
    }
    cur.restore(p);
  }
  if (cur.eof()) [[unlikely]] {
    return cur.make_err(errc::truncated_data, "unexpected end of CBOR input");
  }

  if constexpr (std::same_as<U, std::nullptr_t>) {
    const std::byte* p = cur.cur();
    const std::byte* start = p;
    const std::byte* err_pos = p;
    cbor_head h{};
    errc ec{};
    std::string_view msg{};
    if (!try_read_head(p, cur.end(), h, ec, err_pos, msg)) [[unlikely]] {
      cur.restore(p);
      return make_error(ec, static_cast<size_t>(err_pos - cur.begin()), msg);
    }
    cur.restore(p);
    if (h.major == 7u && (h.ai == 22u || h.ai == 23u)) {
      val = nullptr;
      return {};
    }
    return make_error(errc::type_mismatch,
                      static_cast<size_t>(start - cur.begin()),
                      "expected CBOR null");
  }
  else if constexpr (bool_type<U>) {
    return read_bool_value(cur, val, opts.max_depth);
  }
  else if constexpr (std::same_as<U, char>) {
    key_storage.clear();
    if (auto r = read_string_or_bytes(
            cur, 3u, opts.max_depth,
            [&](std::string_view sv) { key_storage.append(sv); });
        !r) {
      return r;
    }
    if (key_storage.size() != 1u) {
      return cur.make_err(errc::type_mismatch,
                          "expected 1-byte CBOR text string for char");
    }
    val = key_storage[0];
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
        if constexpr (U::extent != std::dynamic_extent) {
          if (sv->size() != U::extent) {
            return cur.make_err(
                errc::type_mismatch,
                "CBOR byte string length mismatch for fixed span");
          }
          val = U(reinterpret_cast<const std::byte*>(sv->data()), U::extent);
        }
        else {
          val = U(reinterpret_cast<const std::byte*>(sv->data()), sv->size());
        }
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
    if ((std::to_integer<uint8_t>(*cur.cur()) >> 5) == 3u) {
      const size_t off = cur.offset();
      key_storage.clear();
      if (auto r = read_string_or_bytes(
              cur, 3u, opts.max_depth,
              [&](std::string_view sv) { key_storage.append(sv); });
          !r) {
        return r;
      }
      auto e = refl::name_to_enum<U>(key_storage);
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
      const std::byte* p = cur.cur();
      const std::byte* const end = cur.end();
      const uint8_t ib = std::to_integer<uint8_t>(*p);
      if ((ib >> 5) == target_major) [[likely]] {
        const uint8_t ai = ib & 0x1Fu;
        if (ai <= 23u && static_cast<size_t>(end - (p + 1)) >= ai) [[likely]] {
          val.assign(reinterpret_cast<const char*>(p + 1), ai);
          cur.restore(p + 1 + ai);
          return {};
        }
      }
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
    return read_cbor_value_impl<AsBinary>(cur, *val, opts, depth + 1,
                                          key_storage);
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
    return read_cbor_value_impl<AsBinary>(cur, *val, opts, depth + 1,
                                          key_storage);
  }
  else if constexpr (variant_type<U>) {
    const size_t off = cur.offset();
    const auto* saved = cur.save();
    bool matched = false;
    error last_err{};
    auto r = read_cbor_variant_alt<0, AsBinary>(cur, val, saved, opts, depth,
                                                matched, last_err, key_storage);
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
    const std::byte* p = cur.cur();
    const std::byte* start = p;
    const std::byte* err_pos = p;
    cbor_head h{};
    errc ec{};
    std::string_view msg{};
    if (!try_read_head(p, cur.end(), h, ec, err_pos, msg)) [[unlikely]] {
      cur.restore(p);
      return make_error(ec, static_cast<size_t>(err_pos - cur.begin()), msg);
    }
    cur.restore(p);
    if (h.major != 4u) [[unlikely]] {
      return make_error(errc::type_mismatch,
                        static_cast<size_t>(start - cur.begin()),
                        "expected CBOR array");
    }
    val.clear();
    if (!h.indefinite) [[likely]] {
      if (h.arg > static_cast<uint64_t>(cur.remaining())) [[unlikely]] {
        return make_error(errc::truncated_data,
                          static_cast<size_t>(start - cur.begin()),
                          "CBOR array length exceeds remaining bytes");
      }
      if constexpr (requires { val.reserve(static_cast<size_t>(h.arg)); }) {
        constexpr size_t kMaxInitBytes = 64u * 1024u;
        constexpr size_t kElemSize = sizeof(typename U::value_type) > 0
                                         ? sizeof(typename U::value_type)
                                         : 1u;
        const size_t max_init =
            (kMaxInitBytes / kElemSize) > 0 ? (kMaxInitBytes / kElemSize) : 1u;
        const size_t target = static_cast<size_t>(h.arg);
        val.reserve(target < max_init ? target : max_init);
      }
      for (uint64_t i = 0; i < h.arg; ++i) {
        typename U::value_type item{};
        if (auto r = read_cbor_value_impl<AsBinary>(cur, item, opts, depth + 1,
                                                    key_storage);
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
    while (true) {
      auto next = cur.peek_u8();
      if (!next) return unexpected<error>(next.error());
      if (*next == 0xFFu) {
        (void)cur.read_u8();
        return {};
      }
      typename U::value_type item{};
      if (auto r = read_cbor_value_impl<AsBinary>(cur, item, opts, depth + 1,
                                                  key_storage);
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
  }
  else if constexpr (fixed_array_type<U>) {
    const std::byte* p = cur.cur();
    const std::byte* start = p;
    const std::byte* err_pos = p;
    cbor_head h{};
    errc ec{};
    std::string_view msg{};
    if (!try_read_head(p, cur.end(), h, ec, err_pos, msg)) [[unlikely]] {
      cur.restore(p);
      return make_error(ec, static_cast<size_t>(err_pos - cur.begin()), msg);
    }
    cur.restore(p);
    if (h.major != 4u) [[unlikely]] {
      return make_error(errc::type_mismatch,
                        static_cast<size_t>(start - cur.begin()),
                        "expected CBOR array");
    }
    const size_t expected_sz = std::size(val);
    if (!h.indefinite) {
      if (h.arg != static_cast<uint64_t>(expected_sz)) {
        return make_error(errc::type_mismatch,
                          static_cast<size_t>(start - cur.begin()),
                          "CBOR array size does not match fixed array");
      }
      for (size_t i = 0; i < expected_sz; ++i) {
        if (auto r = read_cbor_value_impl<AsBinary>(cur, val[i], opts,
                                                    depth + 1, key_storage);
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
      if (auto r = read_cbor_value_impl<AsBinary>(cur, val[i], opts, depth + 1,
                                                  key_storage);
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
    const std::byte* p = cur.cur();
    const std::byte* start = p;
    const std::byte* err_pos = p;
    cbor_head h{};
    errc ec{};
    std::string_view msg{};
    if (!try_read_head(p, cur.end(), h, ec, err_pos, msg)) [[unlikely]] {
      cur.restore(p);
      return make_error(ec, static_cast<size_t>(err_pos - cur.begin()), msg);
    }
    cur.restore(p);
    if (h.major != 5u) [[unlikely]] {
      return make_error(errc::type_mismatch,
                        static_cast<size_t>(start - cur.begin()),
                        "expected CBOR map");
    }
    val.clear();
    using key_t = typename U::key_type;
    using mapped_t = typename U::mapped_type;
    if (!h.indefinite) {
      if (h.arg > static_cast<uint64_t>(cur.remaining() / 2u)) {
        return make_error(errc::truncated_data,
                          static_cast<size_t>(start - cur.begin()),
                          "CBOR map count exceeds remaining bytes");
      }
      for (uint64_t i = 0; i < h.arg; ++i) {
        key_t k{};
        if (auto kr = read_cbor_value_impl<false>(cur, k, opts, depth + 1,
                                                  key_storage);
            !kr) {
          return kr;
        }
        mapped_t v{};
        if (auto vr = read_cbor_value_impl<AsBinary>(cur, v, opts, depth + 1,
                                                     key_storage);
            !vr) {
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
      if (auto kr = read_cbor_value_impl<false>(cur, k, opts, depth + 1,
                                                key_storage);
          !kr) {
        return kr;
      }
      mapped_t v{};
      if (auto vr = read_cbor_value_impl<AsBinary>(cur, v, opts, depth + 1,
                                                   key_storage);
          !vr) {
        return vr;
      }
      val.insert_or_assign(std::move(k), std::move(v));
    }
  }
  else if constexpr (pair_type<U>) {
    const std::byte* p = cur.cur();
    const std::byte* start = p;
    const std::byte* err_pos = p;
    cbor_head h{};
    errc ec{};
    std::string_view msg{};
    if (!try_read_head(p, cur.end(), h, ec, err_pos, msg)) [[unlikely]] {
      cur.restore(p);
      return make_error(ec, static_cast<size_t>(err_pos - cur.begin()), msg);
    }
    cur.restore(p);
    if (h.major != 4u) [[unlikely]] {
      return make_error(errc::type_mismatch,
                        static_cast<size_t>(start - cur.begin()),
                        "expected CBOR array for pair");
    }
    if (!h.indefinite) {
      if (h.arg != 2u) {
        return make_error(errc::type_mismatch,
                          static_cast<size_t>(start - cur.begin()),
                          "expected 2-element CBOR array for pair");
      }
      if (auto r1 = read_cbor_value_impl<false>(cur, val.first, opts, depth + 1,
                                                key_storage);
          !r1) {
        return r1;
      }
      return read_cbor_value_impl<false>(cur, val.second, opts, depth + 1,
                                         key_storage);
    }
    auto p1 = cur.peek_u8();
    if (!p1) return unexpected<error>(p1.error());
    if (*p1 == 0xFFu) {
      return cur.make_err(errc::type_mismatch,
                          "too few elements in indefinite CBOR array for pair");
    }
    if (auto r1 = read_cbor_value_impl<false>(cur, val.first, opts, depth + 1,
                                              key_storage);
        !r1) {
      return r1;
    }
    auto p2 = cur.peek_u8();
    if (!p2) return unexpected<error>(p2.error());
    if (*p2 == 0xFFu) {
      return cur.make_err(errc::type_mismatch,
                          "too few elements in indefinite CBOR array for pair");
    }
    if (auto r2 = read_cbor_value_impl<false>(cur, val.second, opts, depth + 1,
                                              key_storage);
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
    const std::byte* p = cur.cur();
    const std::byte* start = p;
    const std::byte* err_pos = p;
    cbor_head h{};
    errc ec{};
    std::string_view msg{};
    if (!try_read_head(p, cur.end(), h, ec, err_pos, msg)) [[unlikely]] {
      cur.restore(p);
      return make_error(ec, static_cast<size_t>(err_pos - cur.begin()), msg);
    }
    cur.restore(p);
    if (h.major != 4u) [[unlikely]] {
      return make_error(errc::type_mismatch,
                        static_cast<size_t>(start - cur.begin()),
                        "expected CBOR array for tuple");
    }
    if (!h.indefinite) {
      if (h.arg != static_cast<uint64_t>(N)) {
        return make_error(errc::type_mismatch,
                          static_cast<size_t>(start - cur.begin()),
                          "CBOR array size mismatch for tuple");
      }
      return read_cbor_tuple_definite<0>(cur, val, opts, depth + 1,
                                         key_storage);
    }
    return read_cbor_tuple_indefinite<0>(cur, val, opts, depth + 1,
                                         key_storage);
  }
  else if constexpr (refl::reflectable<U>) {
    constexpr size_t N = refl::meta<U>::count;
    const std::byte* p = cur.cur();
    const std::byte* start = p;
    const std::byte* err_pos = p;
    cbor_head h{};
    errc ec{};
    std::string_view msg{};
    if (!try_read_head(p, cur.end(), h, ec, err_pos, msg)) [[unlikely]] {
      cur.restore(p);
      return make_error(ec, static_cast<size_t>(err_pos - cur.begin()), msg);
    }
    cur.restore(p);
    const size_t obj_off = static_cast<size_t>(start - cur.begin());

    if (opts.struct_as_array) {
      if (h.major != 4u) [[unlikely]] {
        return make_error(errc::type_mismatch, obj_off,
                          "expected CBOR array for struct");
      }
      if (!h.indefinite) [[likely]] {
        if (h.arg != static_cast<uint64_t>(N)) [[unlikely]] {
          return make_error(errc::type_mismatch, obj_off,
                            "CBOR array size mismatch for struct");
        }
        return refl::for_each_field(
            val, [&](auto& field, auto info) -> expected<void, error> {
              constexpr bool is_bin =
                  decltype(info)::template has_attr<iguana::binary_t>;
              return read_cbor_value_impl<is_bin>(cur, field, opts, depth + 1,
                                                  key_storage);
            });
      }
      auto fr = refl::for_each_field(
          val, [&](auto& field, auto info) -> expected<void, error> {
            auto pk = cur.peek_u8();
            if (!pk) return unexpected<error>(pk.error());
            if (*pk == 0xFFu) {
              return cur.make_err(
                  errc::type_mismatch,
                  "too few elements in indefinite CBOR array for struct");
            }
            constexpr bool is_bin =
                decltype(info)::template has_attr<iguana::binary_t>;
            return read_cbor_value_impl<is_bin>(cur, field, opts, depth + 1,
                                                key_storage);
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
      if (h.major != 5u) [[unlikely]] {
        return make_error(errc::type_mismatch, obj_off,
                          "expected CBOR map for struct");
      }
      if (!h.indefinite &&
          h.arg > static_cast<uint64_t>(cur.remaining() / 2u)) [[unlikely]] {
        return make_error(errc::truncated_data, obj_off,
                          "CBOR map count exceeds remaining bytes");
      }

      constexpr bool has_req = has_required_fields<U>();
      std::array<bool, (N > 0 ? N : 1)> seen{};
      size_t hint_idx = 0;

      auto handle_entry = [&](uint64_t) -> expected<void, error> {
        const size_t key_off = cur.offset();
        std::string_view ksv{};
        error key_err{};
        if (!try_read_text_key(cur, key_storage, opts.max_depth, ksv, key_err))
            [[unlikely]] {
          return unexpected<error>(key_err);
        }

        if constexpr (N == 0) {
          if (!opts.allow_unknown_fields) {
            return make_error(errc::unknown_field, key_off,
                              "unknown field in CBOR");
          }
          return skip_value(cur, opts.max_depth, depth + 1);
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
                return read_cbor_value_impl<is_bin>(cur, field, opts, depth + 1,
                                                    key_storage);
              });
          if (!dr) [[unlikely]] {
            return unexpected<error>(std::move(dr).error());
          }
          if (!*dr) [[unlikely]] {
            if (!opts.allow_unknown_fields) {
              return make_error(errc::unknown_field, key_off,
                                "unknown field in CBOR");
            }
            return skip_value(cur, opts.max_depth, depth + 1);
          }
          return {};
        }
      };

      if (!h.indefinite) [[likely]] {
        for (uint64_t i = 0; i < h.arg; ++i) {
          if (auto er = handle_entry(i); !er) [[unlikely]] {
            return er;
          }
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
}

}  // namespace iguana::cbor::detail
