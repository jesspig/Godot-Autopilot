#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace gda {
namespace cli {
namespace json {

void append_string(std::string& out, std::string_view value);
void append_int(std::string& out, long long value);
void append_double(std::string& out, double value);
void append_bool(std::string& out, bool value);
void append_null(std::string& out);

}  // namespace json
}  // namespace cli
}  // namespace gda
