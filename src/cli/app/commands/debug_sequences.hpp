#pragma once

#include <string>
#include <vector>

#include "app/commands/context.hpp"
#include "app/native.hpp"

namespace gda {
namespace cli {
namespace app {

int debug_sequence(const CommandContext& context, const std::string& sub,
                   const std::vector<std::string>& positional, const ChannelFactory& factory);

}  // namespace app
}  // namespace cli
}  // namespace gda
