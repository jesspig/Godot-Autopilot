#include "app/commands/logs.hpp"

#include <cstddef>
#include <string>
#include <vector>

#include "app/commands/helpers.hpp"
#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "services/target/target.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

constexpr char kNoCliRecords[] = "[gda] no CLI trace records yet";

int tail_size(const CommandContext& context) {
  std::string text;
  if (!context.options->option_text("tailText", text)) return 50;
  if (text.empty()) return 50;
  char* end = nullptr;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (end == nullptr || *end != '\0' || value <= 0) return 50;
  return static_cast<int>(value);
}

int usage_error(const std::string& message) {
  std::string line = "[gda] ";
  line += message;
  line.push_back('\n');
  gda::cli::platform::write_stderr(line);
  return 3;
}

int target_error(const CommandContext& context) {
  const target::TargetResult resolution = target::resolve_native_target(
      selector_from(*context.options), context.targets, context.cwd, context.plugin_root);
  if (resolution.ok) return 0;
  error_line(resolution.failure.message);
  if (!resolution.failure.suggestion.empty()) {
    std::string line = "[gda] suggestion: ";
    line += resolution.failure.suggestion;
    line.push_back('\n');
    gda::cli::platform::write_stderr(line);
  }
  return resolution.failure.exit_code;
}

JsonValue streams_payload() {
  JsonValue payload = JsonValue::object();
  payload.set("streams", JsonValue::array());
  return payload;
}

}  // namespace

int logs_list(const CommandContext& context) {
  write_payload(context, streams_payload(), "logs.list", true);
  return 0;
}

int logs_show(const CommandContext& context) {
  write_payload(context, streams_payload(), "logs.show", true);
  return 0;
}

int logs_cli(const CommandContext& context) {
  std::vector<std::string> lines;
  JsonValue payload = JsonValue::object();
  payload.set("id", JsonValue::string("cli"));
  payload.set("source", JsonValue::string("cli"));
  if (lines.empty()) lines.push_back(kNoCliRecords);
  const int tail = tail_size(context);
  if (static_cast<int>(lines.size()) > tail) lines.erase(lines.begin(), lines.end() - tail);
  JsonValue array = JsonValue::array();
  for (const std::string& line : lines) array.push(JsonValue::string(line));
  payload.set("lines", std::move(array));
  payload.set("count", JsonValue::number(static_cast<double>(lines.size())));
  payload.set("export_path", JsonValue::string(""));
  model::EnvelopeMeta meta;
  meta.instance_id = "cli";
  write_payload_meta(context, std::move(payload), "logs.cli", true, meta);
  return 0;
}

int logs_editor(const CommandContext& context, const std::vector<std::string>& positional) {
  std::string id;
  if (!positional.empty()) {
    id = positional[0];
  } else {
    context.options->option_text("id", id);
  }
  if (id.empty()) return usage_error("usage: gda logs editor <id> [--tail <n>] (or --id)");
  return report_failure(context, "logs.editor",
                        "unknown instance: " + id + " (run \"gda list\" to see running instances)",
                        std::string(), 2, false, false);
}

int logs_game(const CommandContext& context) {
  const int code = target_error(context);
  if (code != 0) return code;
  write_payload(context, streams_payload(), "logs.game", true);
  return 0;
}

int logs_plugin(const CommandContext& context) {
  const int code = target_error(context);
  if (code != 0) return code;
  write_payload(context, streams_payload(), "logs.plugin", true);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
