#pragma once

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

int skills_list(const CommandContext& context);
int skills_show(const CommandContext& context, const std::vector<std::string>& positional);

}  // namespace app
}  // namespace cli
}  // namespace gda
