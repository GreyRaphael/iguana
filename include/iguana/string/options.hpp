#pragma once

#include <cstddef>
#include <cstdint>

namespace iguana::string {

struct format {};

struct write_options {
  bool show_size = true;
  bool show_nested_size = false;
  bool pretty = false;
  uint8_t indent = 2;
  bool quote_strings = true;
  bool escape_strings = true;
  bool write_enum_as_string = true;
  size_t max_elements = 0;
  size_t max_binary_bytes = 32;
  uint32_t max_depth = 64;
};

}  // namespace iguana::string
