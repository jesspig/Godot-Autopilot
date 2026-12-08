#include "model/json_text.hpp"

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>

namespace gda {
namespace cli {
namespace json {
namespace {

constexpr char kHexDigits[] = "0123456789abcdef";

void append_code_unit(std::string& out, unsigned int unit) {
  out += "\\u";
  out += kHexDigits[(unit >> 12) & 0x0f];
  out += kHexDigits[(unit >> 8) & 0x0f];
  out += kHexDigits[(unit >> 4) & 0x0f];
  out += kHexDigits[unit & 0x0f];
}

void append_control(std::string& out, unsigned int value) {
  switch (value) {
    case 0x08:
      out += "\\b";
      return;
    case 0x09:
      out += "\\t";
      return;
    case 0x0a:
      out += "\\n";
      return;
    case 0x0c:
      out += "\\f";
      return;
    case 0x0d:
      out += "\\r";
      return;
    case 0x22:
      out += "\\\"";
      return;
    case 0x5c:
      out += "\\\\";
      return;
    default:
      break;
  }
  out += "\\u00";
  out += kHexDigits[(value >> 4) & 0x0f];
  out += kHexDigits[value & 0x0f];
}

std::size_t decode_utf8(std::string_view text, std::size_t index, unsigned int& value) {
  const unsigned char first = static_cast<unsigned char>(text[index]);
  if (first < 0x80) {
    value = first;
    return 1;
  }
  std::size_t length = 0;
  unsigned int accumulator = 0;
  if ((first & 0xe0) == 0xc0) {
    length = 2;
    accumulator = first & 0x1f;
  } else if ((first & 0xf0) == 0xe0) {
    length = 3;
    accumulator = first & 0x0f;
  } else if ((first & 0xf8) == 0xf0) {
    length = 4;
    accumulator = first & 0x07;
  } else {
    value = 0xfffd;
    return 1;
  }
  if (index + length > text.size()) {
    value = 0xfffd;
    return 1;
  }
  for (std::size_t offset = 1; offset < length; ++offset) {
    const unsigned char next = static_cast<unsigned char>(text[index + offset]);
    if ((next & 0xc0) != 0x80) {
      value = 0xfffd;
      return 1;
    }
    accumulator = (accumulator << 6) | (next & 0x3f);
  }
  value = accumulator;
  return length;
}

}  // namespace

void append_string(std::string& out, std::string_view value) {
  out += '"';
  std::size_t index = 0;
  while (index < value.size()) {
    const unsigned char byte = static_cast<unsigned char>(value[index]);
    if (byte < 0x20 || byte == '"' || byte == '\\') {
      append_control(out, byte);
      ++index;
      continue;
    }
    if (byte < 0x80) {
      out += static_cast<char>(byte);
      ++index;
      continue;
    }
    unsigned int code_point = 0;
    const std::size_t consumed = decode_utf8(value, index, code_point);
    if (consumed == 1 && code_point == 0xfffd) {
      append_control(out, 0xfffd);
      ++index;
      continue;
    }
    if (code_point >= 0xd800 && code_point <= 0xdfff) {
      append_code_unit(out, code_point);
      index += consumed;
      continue;
    }
    if (code_point > 0xffff) {
      const unsigned int adjusted = code_point - 0x10000;
      append_code_unit(out, 0xd800 + (adjusted >> 10));
      append_code_unit(out, 0xdc00 + (adjusted & 0x3ff));
      index += consumed;
      continue;
    }
    out.append(value.substr(index, consumed));
    index += consumed;
  }
  out += '"';
}

void append_int(std::string& out, long long value) {
  char buffer[32];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  out.append(buffer, static_cast<std::size_t>(result.ptr - buffer));
}

void append_double(std::string& out, double value) {
  if (!std::isfinite(value)) {
    out += "null";
    return;
  }
  if (value == 0.0) {
    out += '0';
    return;
  }
  const bool negative = value < 0.0;
  const double magnitude = negative ? -value : value;
  char buffer[64];
  const auto result = std::to_chars(buffer, buffer + sizeof(buffer), magnitude, std::chars_format::scientific);
  const std::string_view text(buffer, static_cast<std::size_t>(result.ptr - buffer));
  const std::size_t marker = text.find('e');
  if (marker == std::string_view::npos) {
    out += text;
    return;
  }
  const std::string_view mantissa = text.substr(0, marker);
  const int exponent = std::atoi(std::string(text.substr(marker + 1)).c_str());
  std::string digits;
  digits.reserve(mantissa.size());
  for (const char ch : mantissa) {
    if (ch != '.') digits += ch;
  }
  while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
  const int digit_count = static_cast<int>(digits.size());
  const int point = exponent + 1;
  std::string body;
  if (digit_count <= point && point <= 21) {
    body = digits;
    body.append(static_cast<std::size_t>(point - digit_count), '0');
  } else if (point > 0 && point <= 21) {
    body = digits.substr(0, static_cast<std::size_t>(point));
    body += '.';
    body += digits.substr(static_cast<std::size_t>(point));
  } else if (point > -6 && point <= 0) {
    body = "0.";
    body.append(static_cast<std::size_t>(-point), '0');
    body += digits;
  } else {
    body = digits.substr(0, 1);
    if (digit_count > 1) {
      body += '.';
      body += digits.substr(1);
    }
    body += 'e';
    const int decimal_exponent = point - 1;
    body += decimal_exponent >= 0 ? '+' : '-';
    body += std::to_string(decimal_exponent >= 0 ? decimal_exponent : -decimal_exponent);
  }
  if (negative) out += '-';
  out += body;
}

void append_bool(std::string& out, bool value) { out += value ? "true" : "false"; }

void append_null(std::string& out) { out += "null"; }

}  // namespace json
}  // namespace cli
}  // namespace gda
