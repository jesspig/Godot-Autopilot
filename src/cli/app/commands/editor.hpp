#pragma once

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

int editor_status(const CommandContext& context);
int editor_ping(const CommandContext& context);
int editor_list(const CommandContext& context);

}  // namespace app
}  // namespace cli
}  // namespace gda
