#pragma once

#include <string>
#include <vector>

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

int trace_list(const CommandContext& context);
int trace_show(const CommandContext& context, const std::vector<std::string>& positional);
int trace_slow(const CommandContext& context);
int trace_failures(const CommandContext& context);
int trace_summary(const CommandContext& context);
int trace_export(const CommandContext& context, const std::vector<std::string>& positional);

}  // namespace app
}  // namespace cli
}  // namespace gda
