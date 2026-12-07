#include "app/commands/docs.hpp"

#include <string>
#include <vector>

#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

std::string search_path_godot() {
  std::string path_text;
  if (!gda::cli::platform::env_get_non_empty("PATH", path_text)) return std::string();
  const char separator = gda::cli::platform::path_separator() == '\\' ? ';' : ':';
  const std::vector<std::string> names = gda::cli::platform::path_separator() == '\\'
                                             ? std::vector<std::string>{"godot.exe", "godot4.exe"}
                                             : std::vector<std::string>{"godot", "godot4"};
  std::size_t start = 0;
  while (start <= path_text.size()) {
    const std::size_t end = path_text.find(separator, start);
    const std::string directory =
        end == std::string::npos ? path_text.substr(start) : path_text.substr(start, end - start);
    if (!directory.empty()) {
      for (const std::string& name : names) {
        const std::string candidate = gda::cli::platform::path_join(directory, name);
        if (gda::cli::platform::fs_exists(candidate) && !gda::cli::platform::fs_is_directory(candidate)) {
          return candidate;
        }
      }
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return std::string();
}

std::string resolve_godot(const CommandContext& context) {
  std::string explicit_path;
  if (context.options->option_text("godot", explicit_path) && !explicit_path.empty()) {
    return gda::cli::platform::path_absolute(explicit_path);
  }
  return search_path_godot();
}

}  // namespace

int docs_status(const CommandContext& context) {
  const std::string godot = resolve_godot(context);
  JsonValue payload = JsonValue::object();
  JsonValue project = JsonValue::object();
  project.set("path", JsonValue::string(context.cwd));
  project.set("pinned", JsonValue::null_value());
  payload.set("project", std::move(project));
  payload.set("live", JsonValue::boolean(false));
  if (godot.empty()) {
    payload.set("resolved", JsonValue::null_value());
    payload.set("resolution_error",
                JsonValue::string("cannot locate the Godot executable (pass --godot or put godot on PATH)"));
  } else {
    JsonValue resolved = JsonValue::object();
    resolved.set("path", JsonValue::string(godot));
    payload.set("resolved", std::move(resolved));
    payload.set("resolution_error", JsonValue::string(""));
  }
  payload.set("cache", JsonValue::null_value());
  payload.set("buckets", JsonValue::array());
  write_payload(context, std::move(payload), "docs", true);
  return 0;
}

int docs_clear(const CommandContext& context) {
  std::string engine;
  const bool has_engine = context.options->option_text("engine", engine) && !engine.empty();
  const bool all_buckets = context.options->option_boolean("--all-buckets") ||
                           context.options->option_boolean("allBuckets") ||
                           context.options->option_boolean("all");
  const bool force_clear = context.options->option_boolean("--force-clear") ||
                           context.options->option_boolean("force");
  if (!has_engine && !(all_buckets && force_clear)) {
    return report_failure(context, "docs", "docs clear requires --engine <x.y> or --all-buckets --force-clear",
                          std::string(), 3, false, false);
  }
  JsonValue payload = JsonValue::object();
  payload.set("ok", JsonValue::boolean(true));
  payload.set("removed", JsonValue::number(0));
  write_payload(context, std::move(payload), "docs", true);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
