#include "app/commands/dispatch.hpp"

#include <string>
#include <vector>

#include "app/commands/editor.hpp"
#include "app/commands/project.hpp"
#include "app/commands/tool.hpp"
#include "app/output.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

int usage_failure(const CommandContext& context, const std::string& command, const std::string& message) {
  return report_failure(context, command, message, std::string(), 3, false, true);
}

}  // namespace

bool dispatch_supported(std::string_view group) {
  return group == "editor" || group == "project" || group == "tool";
}

int dispatch_group(std::string_view group, const std::string& sub, const std::vector<std::string>& positional,
                   const CommandContext& context) {
  if (group == "editor") {
    if (sub == "status") return editor_status(context);
    if (sub == "ping") return editor_ping(context);
    if (sub == "list") return editor_list(context);
    return usage_failure(context, "editor." + sub,
                         "unknown editor subcommand: " + sub +
                             " (expected status/list/start/stop/restart/ping)");
  }
  if (group == "project") {
    if (sub == "list") return project_list(context);
    if (sub == "info") {
      if (positional.empty()) {
        return usage_failure(context, "project.info", "project info requires <dir|hash>.");
      }
      return project_info(context, positional[0]);
    }
    if (sub == "open") {
      if (positional.empty()) return usage_failure(context, "project.open", "project open requires <dir>.");
      return report_failure(context, "project.open",
                            "project open is not available in this build yet; run 'gda start --project <dir>'.",
                            std::string(), 3, false, true);
    }
    return usage_failure(context, "project." + sub,
                         "unknown project subcommand: " + sub + " (expected list/info/open)");
  }
  if (group == "tool") {
    if (sub == "list") return tool_list(context);
    if (sub == "categories") return tool_categories(context);
    if (sub == "search") return tool_search(context, positional);
    if (sub == "describe") return tool_describe(context, positional);
    return usage_failure(context, "tool." + sub,
                         "unknown tool subcommand: " + sub + " (expected list/search/describe/categories)");
  }
  return usage_failure(context, std::string(group) + "." + sub, "unsupported command group: " +
                                                                       std::string(group));
}

}  // namespace app
}  // namespace cli
}  // namespace gda
