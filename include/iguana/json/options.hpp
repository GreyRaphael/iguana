#pragma once

#include <cstdint>

namespace iguana::json {

struct format {};

struct write_options {
  bool pretty = false;
  uint8_t indent = 2;
  bool escape_unicode = false;
  bool write_enum_as_string = true;
  bool allow_nan_inf_as_null = false;
};

struct read_options {
  bool allow_unknown_fields = true;
  bool allow_comments = false;
  bool allow_trailing_commas = false;
  uint32_t max_depth = 128;
};

}  // namespace iguana::json
