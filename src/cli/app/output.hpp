#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "app/commands/context.hpp"
#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace app {

void error_line(std::string_view message);
void write_payload(const CommandContext& context, model::JsonValue payload, std::string_view command, bool ok);
int report_failure(const CommandContext& context, std::string_view command, const std::string& message,
                   const std::string& suggestion, int exit_code, bool request_sent, bool print_help);

}  // namespace app
}  // namespace cli
}  // namespace gda
