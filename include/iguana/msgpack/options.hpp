#pragma once

#include <cstdint>

namespace iguana::msgpack {

struct format {};

struct write_options {
  bool struct_as_array = false;
  bool write_enum_as_string = true;
};

struct read_options {
  bool struct_as_array = false;
  bool allow_unknown_fields = true;
  uint32_t max_depth = 128;
};

}  // namespace iguana::msgpack
