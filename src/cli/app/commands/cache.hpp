#pragma once

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

int cache_list(const CommandContext& context);
int cache_info(const CommandContext& context);
int cache_clear(const CommandContext& context);

}  // namespace app
}  // namespace cli
}  // namespace gda
