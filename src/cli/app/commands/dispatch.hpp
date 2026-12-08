#pragma once

#include <string>
#include <vector>

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

bool dispatch_supported(std::string_view group);
int dispatch_group(std::string_view group, const std::string& sub, const std::vector<std::string>& positional,
                   const CommandContext& context);

bool legacy_supported(std::string_view name);
int dispatch_legacy(std::string_view name, const std::vector<std::string>& positional,
                    const CommandContext& context);

}  // namespace app
}  // namespace cli
}  // namespace gda
