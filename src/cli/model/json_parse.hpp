#pragma once

#include <string>
#include <string_view>

#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace model {

bool parse_json(std::string_view text, JsonValue& out, std::string& error);

}  // namespace model
}  // namespace cli
}  // namespace gda
