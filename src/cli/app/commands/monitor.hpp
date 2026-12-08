#pragma once

#include <string>

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

int monitor_report_file(const CommandContext& context, const std::string& file);

}  // namespace app
}  // namespace cli
}  // namespace gda
