#pragma once

#include <string>
#include <vector>

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

int install_skills(const CommandContext& context);
int install_plugin(const CommandContext& context);

}  // namespace app
}  // namespace cli
}  // namespace gda
