#pragma once

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

int docs_status(const CommandContext& context);
int docs_sync(const CommandContext& context);
int docs_search(const CommandContext& context, const std::vector<std::string>& positional);
int docs_class(const CommandContext& context, const std::vector<std::string>& positional);
int docs_member(const CommandContext& context, const std::vector<std::string>& positional);
int docs_clear(const CommandContext& context);

}  // namespace app
}  // namespace cli
}  // namespace gda
