#pragma once

#include <string>
#include <vector>

#include "app/commands/context.hpp"
#include "app/native.hpp"

namespace gda {
namespace cli {
namespace app {

int monitor_command(const CommandContext& context, const std::string& sub,
                    const std::vector<std::string>& positional, const ChannelFactory& factory = ChannelFactory());
int monitor_report_file(const CommandContext& context, const std::string& file);

}  // namespace app
}  // namespace cli
}  // namespace gda
