#include "app/commands/dispatch.hpp"

#include <string>
#include <vector>

#include "app/commands/batch.hpp"
#include "app/commands/cache.hpp"
#include "app/commands/call.hpp"
#include "app/commands/docs.hpp"
#include "app/commands/doctor.hpp"
#include "app/commands/install.hpp"
#include "app/commands/lifecycle.hpp"
#include "app/commands/domain.hpp"
#include "app/commands/editor.hpp"
#include "app/commands/logs.hpp"
#include "app/commands/monitor.hpp"
#include "app/commands/project.hpp"
#include "app/commands/shell.hpp"
#include "app/commands/skills.hpp"
#include "app/commands/tool.hpp"
#include "app/commands/trace.hpp"
#include "app/commands/update.hpp"
#include "app/output.hpp"
#include "platform/platform.hpp"
#include "spec/command_tokens.hpp"
#include "spec/parse_options.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

int usage_failure(const CommandContext& context, const std::string& command, const std::string& message) {
  return report_failure(context, command, message, std::string(), 3, false, true);
}

}  // namespace

bool dispatch_supported(std::string_view group) {
  return group == "editor" || group == "project" || group == "tool" || group == "logs" ||
         group == "trace" || group == "doctor" || group == "shell" || group == "scene" ||
         group == "script" || group == "resource" || group == "game" || group == "debug" ||
         group == "test" || group == "monitor" || group == "job";
}

bool legacy_supported(std::string_view name) {
  return name == "docs" || name == "skills" || name == "cache" || name == "call" || name == "batch" ||
         name == "install" || name == "update";
}

int dispatch_legacy(std::string_view name, const std::vector<std::string>& positional,
                    const CommandContext& context) {
  if (name == "docs") {
    const std::string sub = positional.empty() ? std::string("status") : positional[0];
    if (sub == "status") return docs_status(context);
    if (sub == "sync") return docs_sync(context);
    if (sub == "clear") return docs_clear(context);
    if (sub == "search") {
      std::vector<std::string> rest(positional.begin() + 1, positional.end());
      return docs_search(context, rest);
    }
    if (sub == "class") {
      std::vector<std::string> rest(positional.begin() + 1, positional.end());
      return docs_class(context, rest);
    }
    if (sub == "member") {
      std::vector<std::string> rest(positional.begin() + 1, positional.end());
      return docs_member(context, rest);
    }
    return usage_failure(context, "docs." + sub,
                         "docs " + sub + " is not available in this build yet; the read-only surface covers "
                                        "status and clear.");
  }
  if (name == "skills") {
    if (positional.empty()) return skills_list(context);
    const std::string sub = positional[0];
    if (sub == "list") return skills_list(context);
    if (sub == "show") {
      std::vector<std::string> rest(positional.begin() + 1, positional.end());
      return skills_show(context, rest);
    }
    if (sub == "sync") return skills_sync(context);
    return usage_failure(context, "skills." + sub, "unknown skills subcommand: " + sub +
                                                                  " (expected list, show, or sync)");
  }
  if (name == "install") {
    const std::string sub = positional.empty() ? std::string("skills") : positional[0];
    if (sub == "skills") return install_skills(context);
    if (sub == "plugin") return install_plugin(context);
    return usage_failure(context, "install." + sub,
                         "install requires skills or plugin");
  }
  if (name == "update") return update_run(context);
  if (name == "call") return tool_call(context, positional);
  if (name == "batch") return batch_run(context, positional);
  if (name == "cache") {
    if (positional.size() > 1) {
      return usage_failure(context, "cache", "cache takes at most one subcommand: list|info|clear");
    }
    const std::string sub = positional.empty() ? std::string("list") : positional[0];
    if (sub == "list") return cache_list(context);
    if (sub == "info") return cache_info(context);
    if (sub == "clear" || sub == "clean") return cache_clear(context);
    return usage_failure(context, "cache." + sub, "unknown cache subcommand: " + sub);
  }
  return usage_failure(context, std::string(name), "unsupported command: " + std::string(name));
}

int dispatch_group(std::string_view group, const std::string& sub, const std::vector<std::string>& positional,
                   const CommandContext& context) {
  if (group == "editor") {
    if (sub == "status") return editor_status(context);
    if (sub == "ping") return editor_ping(context);
    if (sub == "list") return editor_list(context);
    if (sub == "start") return start_editor(context);
    if (sub == "stop") return stop_editor(context);
    if (sub == "restart") return restart_editor(context);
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
      gda::cli::spec::OptionsView options = *context.options;
      gda::cli::spec::OptionValue project;
      project.name = "project";
      project.type = gda::cli::spec::FlagType::kString;
      project.text = gda::cli::platform::path_absolute(positional[0]);
      options.add_keyed("project", project);
      CommandContext start_context = context;
      start_context.options = &options;
      return start_editor(start_context);
    }
    return usage_failure(context, "project." + sub,
                         "unknown project subcommand: " + sub + " (expected list/info/open)");
  }
  if (group == "monitor") {
    if (sub == "report") {
      std::string file;
      if (context.options->option_text("file", file) && !file.empty()) return monitor_report_file(context, file);
      std::string text;
      if (context.options->text("--input-file", text) && !text.empty()) return monitor_report_file(context, text);
    }
    if (sub == "status" || sub == "sessions" || sub == "report" || sub == "export") {
      return monitor_command(context, sub, positional);
    }
  }
  if (group == "logs") {
    if (sub == "list") return logs_list(context);
    if (sub == "show") return logs_show(context);
    if (sub == "cli") return logs_cli(context);
    if (sub == "editor") return logs_editor(context, positional);
    if (sub == "game") return logs_game(context);
    if (sub == "plugin") return logs_plugin(context);
    return usage_failure(context, "logs." + sub,
                         "unknown logs subcommand: " + sub + " (expected show/list/editor/cli/game/plugin)");
  }
  if (group == "trace") {
    if (sub == "list") return trace_list(context);
    if (sub == "show") return trace_show(context, positional);
    if (sub == "slow") return trace_slow(context);
    if (sub == "failures") return trace_failures(context);
    if (sub == "summary") return trace_summary(context);
    if (sub == "export") return trace_export(context, positional);
    return usage_failure(context, "trace." + sub,
                         "unknown trace subcommand: " + sub + " (expected list/show/slow/failures/summary/export)");
  }
  if (group == "doctor") {
    if (sub == "run") return doctor_run(context);
    if (sub == "diagnose") return doctor_diagnose(context);
    return usage_failure(context, "doctor." + sub, "unknown doctor subcommand: " + sub + " (expected run/diagnose)");
  }
  if (group == "shell") {
    if (sub == "run") return shell_run(context, std::string());
    return usage_failure(context, "shell." + sub, "unknown shell subcommand: " + sub + " (expected run)");
  }
  if (group == "docs") {
    if (sub == "status") return docs_status(context);
    if (sub == "sync") return docs_sync(context);
    if (sub == "clear") return docs_clear(context);
    if (sub == "search") return docs_search(context, positional);
    if (sub == "class") return docs_class(context, positional);
    if (sub == "member") return docs_member(context, positional);
    return usage_failure(context, "docs." + sub, "unknown docs subcommand: " + sub);
  }
  if (group == "skills") {
    if (sub == "list") return skills_list(context);
    if (sub == "show") return skills_show(context, positional);
    if (sub == "sync") return skills_sync(context);
    return usage_failure(context, "skills." + sub, "unknown skills subcommand: " + sub);
  }
  if (group == "install") {
    if (sub == "skills") return install_skills(context);
    if (sub == "plugin") return install_plugin(context);
    return usage_failure(context, "install." + sub, "install requires skills or plugin");
  }
  if (group == "update") return update_run(context);
  if (group == "cache") {
    if (sub == "list") return cache_list(context);
    if (sub == "info") return cache_info(context);
    if (sub == "clear" || sub == "clean") return cache_clear(context);
    return usage_failure(context, "cache." + sub, "unknown cache subcommand: " + sub);
  }
  if (group == "tool") {
    if (sub == "call") return tool_call(context, positional);
    if (sub == "list") return tool_list(context);
    if (sub == "categories") return tool_categories(context);
    if (sub == "search") return tool_search(context, positional);
    if (sub == "describe") return tool_describe(context, positional);
    return usage_failure(context, "tool." + sub,
                         "unknown tool subcommand: " + sub + " (expected list/search/describe/categories)");
  }
  const gda::cli::spec::CommandSpec* command =
      gda::cli::spec::find_command(std::string(group) + "." + sub);
  if (command == nullptr) {
    const std::string fallback =
        std::string(group) + "." + std::string(gda::cli::spec::default_subcommand(group));
    command = gda::cli::spec::find_command(fallback);
  }
  if (command == nullptr) {
    return usage_failure(context, std::string(group) + "." + sub,
                         "no command spec for " + std::string(group) + "." + sub);
  }
  return domain_command(context, *command, sub, positional);
}

}  // namespace app
}  // namespace cli
}  // namespace gda
