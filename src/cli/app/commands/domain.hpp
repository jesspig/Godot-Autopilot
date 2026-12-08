#pragma once

#include <string>
#include <vector>

#include "app/commands/context.hpp"
#include "app/native.hpp"
#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace app {

int domain_command(const CommandContext& context, const spec::CommandSpec& command, const std::string& sub,
                   const std::vector<std::string>& positional, const ChannelFactory& factory = ChannelFactory());

}  // namespace app
}  // namespace cli
}  // namespace gda
