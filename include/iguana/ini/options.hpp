#pragma once

#include <cstdint>

namespace iguana::ini {

struct format {};

struct write_options {
  char delimiter = '=';
  bool spaces_around_delimiter = true;
  char section_separator = '.';
  char array_delimiter = ',';
  bool write_array_as_repeated_keys = false;
  bool write_enum_as_string = true;
  bool omit_empty_optional = true;
  bool blank_line_between_sections = true;
};

struct read_options {
  bool allow_unknown_fields = true;
  bool allow_duplicate_keys = true;
  bool allow_colon_delimiter = false;
  bool allow_inline_comments = true;
  bool case_insensitive_keys = false;
  char section_separator = '.';
  char array_delimiter = ',';
  uint32_t max_depth = 64;
};

}  // namespace iguana::ini
