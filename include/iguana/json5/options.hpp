#pragma once

#include <cstdint>

namespace iguana::json5 {

struct format {};

struct write_options {
  bool pretty = false;
  uint8_t indent = 2;
  bool unquoted_keys = true;
  bool trailing_commas = false;
  bool single_quotes = false;
  bool escape_unicode = false;
  bool write_enum_as_string = true;
  bool allow_nan_inf = true;
};

struct read_options {
  bool allow_unknown_fields = true;
  uint32_t max_depth = 128;
};

}  // namespace iguana::json5
