#pragma once

#include <string>
#include <vector>

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

int logs_list(const CommandContext& context);
int logs_show(const CommandContext& context);
int logs_cli(const CommandContext& context);
int logs_editor(const CommandContext& context, const std::vector<std::string>& positional);
int logs_game(const CommandContext& context);
int logs_plugin(const CommandContext& context);

}  // namespace app
}  // namespace cli
}  // namespace gda
