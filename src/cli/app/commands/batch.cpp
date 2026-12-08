#include "app/commands/batch.hpp"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "app/commands/helpers.hpp"
#include "app/native.hpp"
#include "app/output.hpp"
#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "services/gcp/request.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

struct BatchOperation {
  std::string tool;
  JsonValue args = JsonValue::object();
  bool confirm = false;
};

struct BatchControl {
  bool stop_on_error = false;
  bool continue_on_error = true;
};

struct BatchResult {
  int index = 0;
  std::string tool;
  bool ok = false;
  JsonValue display;
  std::string error;
};

std::string read_stdin_all() {
  std::string text;
  char buffer[4096];
  std::size_t count = 0;
  while ((count = std::fread(buffer, 1, sizeof(buffer), stdin)) > 0) {
    text.append(buffer, count);
  }
  return text;
}

bool parse_operations(const JsonValue& document, std::vector<BatchOperation>& out, BatchControl& control,
                      std::string& error) {
  const JsonValue* operations = nullptr;
  if (document.is_array()) {
    operations = &document;
  } else if (document.is_object()) {
    operations = document.find("operations");
    const JsonValue* stop = document.find("stop_on_error");
    const JsonValue* cont = document.find("continue_on_error");
    if (stop != nullptr) {
      if (!stop->is_boolean()) {
        error = "batch stop_on_error must be a boolean.";
        return false;
      }
      control.stop_on_error = stop->as_boolean();
    }
    if (cont != nullptr) {
      if (!cont->is_boolean()) {
        error = "batch continue_on_error must be a boolean.";
        return false;
      }
      control.continue_on_error = cont->as_boolean();
    }
    for (const JsonValue::Member& member : document.members()) {
      if (member.first == "operations" || member.first == "stop_on_error" ||
          member.first == "continue_on_error" || member.first == "rollback_on_error") {
        continue;
      }
      error = "batch unknown control key: " + member.first + ".";
      return false;
    }
    if (control.stop_on_error && control.continue_on_error) {
      error = "batch stop_on_error and continue_on_error cannot both be true.";
      return false;
    }
  }
  if (operations == nullptr || !operations->is_array()) {
    error = "batch --args-file must be a JSON array of operations or an object with an operations array.";
    return false;
  }
  for (const JsonValue& item : operations->items()) {
    if (!item.is_object()) {
      error = "batch operations must be JSON objects.";
      return false;
    }
    BatchOperation operation;
    const JsonValue* tool = item.find("tool");
    if (tool == nullptr || !tool->is_string() || tool->as_string().empty()) {
      error = "batch operation requires a tool name.";
      return false;
    }
    operation.tool = tool->as_string();
    const JsonValue* args = item.find("args");
    if (args != nullptr) {
      if (!args->is_object()) {
        error = "batch operation args must be a JSON object.";
        return false;
      }
      operation.args = *args;
    }
    const JsonValue* confirm = item.find("confirm");
    if (confirm != nullptr && confirm->is_boolean()) operation.confirm = confirm->as_boolean();
    out.push_back(std::move(operation));
  }
  return true;
}

std::vector<services::gcp::RequestParam> encode_params(const JsonValue& args) {
  std::vector<services::gcp::RequestParam> params;
  for (const JsonValue::Member& member : args.members()) {
    services::gcp::RequestParam param;
    param.key = member.first;
    param.value = member.second.is_string() ? member.second.as_string() : member.second.dump_compact();
    params.push_back(param);
  }
  return params;
}

JsonValue result_json(const BatchResult& result) {
  JsonValue value = JsonValue::object();
  value.set("index", JsonValue::number(result.index));
  value.set("tool", JsonValue::string(result.tool));
  value.set("ok", JsonValue::boolean(result.ok));
  value.set("display", result.display);
  if (!result.error.empty()) value.set("error", JsonValue::string(result.error));
  return value;
}

}  // namespace

int batch_run(const CommandContext& context, const std::vector<std::string>& positional,
              const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  if (!positional.empty()) {
    return report_failure(context, "tool.batch", "batch takes a single --args-file and no positional arguments.",
                          std::string(), 3, false, true);
  }
  std::string file;
  const bool has_file = options.option_text("argsFile", file);
  std::string args_text;
  if (!has_file) {
    return report_failure(context, "tool.batch", "batch requires --args-file <path> (use - for stdin).",
                          std::string(), 3, false, true);
  }
  if (options.option_text("argsJson", args_text)) {
    return report_failure(context, "tool.batch", "batch uses --args-file only; --args is not supported.",
                          std::string(), 3, false, true);
  }
  std::string text;
  std::string read_error;
  if (file == "-") {
    text = read_stdin_all();
  } else if (!gda::cli::platform::fs_read_file(file, text, read_error)) {
    return report_failure(context, "tool.batch", "cannot read --args-file: " + file, std::string(), 3, false,
                          true);
  }
  JsonValue document;
  std::string parse_error;
  if (!gda::cli::model::parse_json(text, document, parse_error)) {
    return report_failure(context, "tool.batch", "--args-file does not contain valid JSON: " + file,
                          std::string(), 3, false, true);
  }
  std::vector<BatchOperation> operations;
  BatchControl control;
  std::string error;
  if (!parse_operations(document, operations, control, error)) {
    return report_failure(context, "tool.batch", error, std::string(), 3, false, true);
  }

  const target::TargetResult resolution =
      target::resolve_native_target(selector_from(options), context.targets, context.cwd, context.plugin_root);
  if (!resolution.ok) {
    return report_failure(context, "tool.batch", resolution.failure.message, resolution.failure.suggestion,
                          resolution.failure.exit_code, false, true);
  }
  if (!resolution.target.has_endpoint) {
    return report_failure(context, "tool.batch", "no native IPC endpoint is available; pass --socket or --id.",
                          std::string(), 2, false, true);
  }
  const std::string identity = native_identity(resolution.target);
  const int timeout = request_timeout_millis(options);
  std::vector<BatchResult> results;
  std::vector<int> error_codes;
  bool stopped_by_control = false;
  for (std::size_t index = 0; index < operations.size(); ++index) {
    BatchOperation operation = operations[index];
    const std::string risk = tool_risk(operation.tool);
    if (risk == "high" && !operation.confirm) {
      BatchResult result;
      result.index = static_cast<int>(index);
      result.tool = operation.tool;
      result.ok = false;
      result.error = "CONFIRMATION_REQUIRED: each high-risk batch item needs confirm=true (tool.batch[" +
                     std::to_string(index) + "]).";
      JsonValue display = JsonValue::object();
      display.set("error", JsonValue::string(result.error));
      result.display = std::move(display);
      results.push_back(result);
      error_codes.push_back(4);
      if (control.stop_on_error) {
        stopped_by_control = true;
        break;
      }
      continue;
    }
    if (operation.confirm) operation.args.set("confirm", JsonValue::boolean(true));
    const NativeCall call = native_tool_call(resolution.target.endpoint, operation.tool,
                                             encode_params(operation.args), identity, timeout, factory);
    BatchResult result;
    result.index = static_cast<int>(index);
    result.tool = operation.tool;
    if (!call.ok) {
      result.ok = false;
      result.error = call.message;
      JsonValue display = JsonValue::object();
      display.set("error", JsonValue::string(call.message));
      result.display = std::move(display);
      results.push_back(result);
      error_codes.push_back(call.exit_code);
      if (call.exit_code == 2 || call.request_sent) break;
      if (control.stop_on_error) {
        stopped_by_control = true;
        break;
      }
      continue;
    }
    result.ok = true;
    result.display = call.result;
    results.push_back(result);
  }

  int succeeded = 0;
  for (const BatchResult& result : results) {
    if (result.ok) ++succeeded;
  }
  const int failed = static_cast<int>(results.size()) - succeeded;
  const bool partial = failed > 0 && succeeded > 0;
  int exit_code = 0;
  for (const int code : error_codes) {
    if (code == 3 || code == 2 || code == 130 || code == 4) {
      exit_code = code;
      break;
    }
  }
  if (exit_code == 0 && failed > 0) exit_code = 1;

  JsonValue payload = JsonValue::object();
  payload.set("schema_version", JsonValue::number(1));
  payload.set("ok", JsonValue::boolean(failed == 0));
  JsonValue data = JsonValue::object();
  JsonValue array = JsonValue::array();
  for (const BatchResult& result : results) array.push(result_json(result));
  data.set("results", std::move(array));
  data.set("status", JsonValue::string(partial ? "partial" : "complete"));
  data.set("partial", JsonValue::boolean(partial));
  data.set("stop_on_error", JsonValue::boolean(control.stop_on_error));
  data.set("continue_on_error", JsonValue::boolean(control.continue_on_error));
  data.set("stopped_by_control", JsonValue::boolean(stopped_by_control));
  payload.set("data", std::move(data));

  model::EnvelopeMeta meta;
  meta.instance_id = resolution.target.instance_id;
  meta.extra.push_back({"total", JsonValue::number(static_cast<double>(results.size()))});
  meta.extra.push_back({"succeeded", JsonValue::number(succeeded)});
  meta.extra.push_back({"failed", JsonValue::number(failed)});
  meta.extra.push_back({"partial", JsonValue::boolean(partial)});
  write_payload_meta(context, std::move(payload), "tool.batch", true, meta);
  return exit_code;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
