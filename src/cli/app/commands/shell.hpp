#pragma once

#include <string>
#include <vector>

#include "app/commands/context.hpp"
#include "app/native.hpp"

namespace gda {
namespace cli {
namespace app {

int shell_run(const CommandContext& context, const std::string& stdin_text,
              const ChannelFactory& factory = ChannelFactory());

}  // namespace app
}  // namespace cli
}  // namespace gda
