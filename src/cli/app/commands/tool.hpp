#pragma once

#include <string>
#include <vector>

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

int tool_list(const CommandContext& context);
int tool_categories(const CommandContext& context);
int tool_search(const CommandContext& context, const std::vector<std::string>& positional);
int tool_describe(const CommandContext& context, const std::vector<std::string>& positional);

}  // namespace app
}  // namespace cli
}  // namespace gda
