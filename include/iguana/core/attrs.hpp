#pragma once

#include "refl/attrs.hpp"

namespace iguana {

// Format-specific serialization attribute marking string/string_view fields
// as binary byte payloads in MessagePack (bin) and CBOR (Major Type 2).
struct binary_t : refl::attr_tag {};
inline constexpr binary_t binary{};

}  // namespace iguana
