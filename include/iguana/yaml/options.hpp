#pragma once

#include <cstdint>

namespace iguana::yaml {

struct format {};

struct write_options {
  uint8_t indent = 2;
  bool write_enum_as_string = true;
};

struct read_options {
  bool allow_unknown_fields = true;
  uint32_t max_depth = 64;
};

}  // namespace iguana::yaml
