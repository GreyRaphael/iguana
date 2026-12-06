#pragma once

#include <cstdint>

namespace iguana::toml {

struct format {};

struct write_options {
  bool prefer_inline_tables = false;
  bool write_enum_as_string = true;
  bool escape_unicode = false;
  bool blank_line_between_tables = true;
};

struct read_options {
  bool allow_unknown_fields = true;
  uint32_t max_depth = 64;
  bool validate_utf8 = true;
};

}  // namespace iguana::toml
