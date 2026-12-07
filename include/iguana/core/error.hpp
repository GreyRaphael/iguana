#pragma once

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "iguana/core/expected.hpp"

namespace iguana {

enum class errc : uint16_t {
  ok = 0,

  // Common errors
  unexpected_eof,
  invalid_argument,
  type_mismatch,
  invalid_number,
  number_out_of_range,
  invalid_utf8,
  invalid_escape,
  invalid_unicode_escape,
  max_depth_exceeded,
  unknown_field,
  missing_required_field,
  trailing_characters,
  buffer_overflow,
  unsupported_type,

  // JSON errors
  expected_object_open,
  expected_object_close,
  expected_array_open,
  expected_array_close,
  expected_colon,
  expected_comma,
  expected_quote,
  expected_boolean,
  expected_null,
  invalid_comment,
  unescaped_control_char,

  // YAML errors
  invalid_indentation,
  expected_colon_yaml,
  invalid_sequence_item,
  invalid_flow_syntax,
  invalid_scalar,
  duplicate_key,
  unterminated_quote,

  // Protobuf errors
  invalid_varint,
  varint_overflow,
  invalid_wire_type,
  invalid_field_number,
  wire_type_mismatch,
  truncated_data,
  invalid_packed_length,
  unmatched_group,
  invalid_map_entry,

  // JSON5 / MessagePack / CBOR errors
  invalid_hex_number,
  invalid_msgpack_type,
  invalid_cbor_header,
  invalid_cbor_break,

  // TOML / INI errors
  expected_equals,
  invalid_key,
  invalid_table_header,
  invalid_datetime,
  table_redefinition,

  // File I/O errors
  file_open_failed,
  file_read_failed,
  file_write_failed,
};

[[nodiscard]] constexpr std::string_view errc_name(errc code) noexcept {
  switch (code) {
    case errc::ok:
      return "ok";
    case errc::unexpected_eof:
      return "unexpected_eof";
    case errc::invalid_argument:
      return "invalid_argument";
    case errc::type_mismatch:
      return "type_mismatch";
    case errc::invalid_number:
      return "invalid_number";
    case errc::number_out_of_range:
      return "number_out_of_range";
    case errc::invalid_utf8:
      return "invalid_utf8";
    case errc::invalid_escape:
      return "invalid_escape";
    case errc::invalid_unicode_escape:
      return "invalid_unicode_escape";
    case errc::max_depth_exceeded:
      return "max_depth_exceeded";
    case errc::unknown_field:
      return "unknown_field";
    case errc::missing_required_field:
      return "missing_required_field";
    case errc::trailing_characters:
      return "trailing_characters";
    case errc::buffer_overflow:
      return "buffer_overflow";
    case errc::unsupported_type:
      return "unsupported_type";
    case errc::expected_object_open:
      return "expected_object_open";
    case errc::expected_object_close:
      return "expected_object_close";
    case errc::expected_array_open:
      return "expected_array_open";
    case errc::expected_array_close:
      return "expected_array_close";
    case errc::expected_colon:
      return "expected_colon";
    case errc::expected_comma:
      return "expected_comma";
    case errc::expected_quote:
      return "expected_quote";
    case errc::expected_boolean:
      return "expected_boolean";
    case errc::expected_null:
      return "expected_null";
    case errc::invalid_comment:
      return "invalid_comment";
    case errc::unescaped_control_char:
      return "unescaped_control_char";
    case errc::invalid_indentation:
      return "invalid_indentation";
    case errc::expected_colon_yaml:
      return "expected_colon_yaml";
    case errc::invalid_sequence_item:
      return "invalid_sequence_item";
    case errc::invalid_flow_syntax:
      return "invalid_flow_syntax";
    case errc::invalid_scalar:
      return "invalid_scalar";
    case errc::duplicate_key:
      return "duplicate_key";
    case errc::unterminated_quote:
      return "unterminated_quote";
    case errc::invalid_varint:
      return "invalid_varint";
    case errc::varint_overflow:
      return "varint_overflow";
    case errc::invalid_wire_type:
      return "invalid_wire_type";
    case errc::invalid_field_number:
      return "invalid_field_number";
    case errc::wire_type_mismatch:
      return "wire_type_mismatch";
    case errc::truncated_data:
      return "truncated_data";
    case errc::invalid_packed_length:
      return "invalid_packed_length";
    case errc::unmatched_group:
      return "unmatched_group";
    case errc::invalid_map_entry:
      return "invalid_map_entry";
    case errc::invalid_hex_number:
      return "invalid_hex_number";
    case errc::invalid_msgpack_type:
      return "invalid_msgpack_type";
    case errc::invalid_cbor_header:
      return "invalid_cbor_header";
    case errc::invalid_cbor_break:
      return "invalid_cbor_break";
    case errc::expected_equals:
      return "expected_equals";
    case errc::invalid_key:
      return "invalid_key";
    case errc::invalid_table_header:
      return "invalid_table_header";
    case errc::invalid_datetime:
      return "invalid_datetime";
    case errc::table_redefinition:
      return "table_redefinition";
    case errc::file_open_failed:
      return "file_open_failed";
    case errc::file_read_failed:
      return "file_read_failed";
    case errc::file_write_failed:
      return "file_write_failed";
  }
  return "unknown_error";
}

struct error {
  errc code{errc::ok};
  size_t offset{0};
  std::string_view message{};

  [[nodiscard]] constexpr bool ok() const noexcept { return code == errc::ok; }

  constexpr bool operator==(const error&) const noexcept = default;

  [[nodiscard]] std::string describe(std::string_view input = {}) const {
    std::string out;
    out.reserve(64);
    out.push_back('[');
    out.append(errc_name(code));
    out.append("] at offset ");
    char buf[32];
    auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), offset);
    out.append(buf, ptr);

    if (!input.empty() && offset <= input.size()) {
      size_t line = 1;
      size_t col = 1;
      for (size_t i = 0; i < offset; ++i) {
        if (input[i] == '\n') {
          ++line;
          col = 1;
        }
        else {
          ++col;
        }
      }
      out.append(" (line ");
      auto [lp, lec] = std::to_chars(buf, buf + sizeof(buf), line);
      out.append(buf, lp);
      out.append(", col ");
      auto [cp, cec] = std::to_chars(buf, buf + sizeof(buf), col);
      out.append(buf, cp);
      out.push_back(')');
    }

    if (!message.empty()) {
      out.append(": ");
      out.append(message);
    }
    return out;
  }
};

[[nodiscard]] constexpr unexpected<error> make_error(
    errc code, size_t offset = 0, std::string_view msg = {}) noexcept {
  return unexpected<error>(error{code, offset, msg});
}

}  // namespace iguana
