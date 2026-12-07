#pragma once

#include <string>
#include <vector>

#include "app/commands/context.hpp"
#include "app/native.hpp"

namespace gda {
namespace cli {
namespace app {

int start_editor(const CommandContext& context, const ChannelFactory& factory = ChannelFactory());
int stop_editor(const CommandContext& context);
int restart_editor(const CommandContext& context);

}  // namespace app
}  // namespace cli
}  // namespace gda
