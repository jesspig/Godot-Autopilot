#pragma once

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

int skills_list(const CommandContext& context);
int skills_show(const CommandContext& context, const std::vector<std::string>& positional);
int skills_sync(const CommandContext& context);

}  // namespace app
}  // namespace cli
}  // namespace gda
