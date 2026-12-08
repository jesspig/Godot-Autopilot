#include "app/commands/call.hpp"

#include <cstdint>

#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "app/commands/helpers.hpp"
#include "app/native.hpp"
#include "app/output.hpp"
#include "model/json_parse.hpp"
#include "model/json_text.hpp"
#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "services/gcp/request.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

std::string confirmation_text(const std::string& command, const std::string& tool, const std::string& target,
                              const std::string& risk, const std::string& args_json, int items) {
  std::string text = "confirm " + command + ": tool=" + tool + " target=" + (target.empty() ? "(none)" : target) +
                     " risk=" + risk + " args=" + args_json;
  if (items > 0) text += " items=" + std::to_string(items);
  return text;
}

bool load_arguments(const CommandContext& context, JsonValue& out, std::string& error) {
  const spec::OptionsView& options = *context.options;
  std::string args_text;
  std::string file_text;
  const bool has_args = options.option_text("argsJson", args_text);
  const bool has_file = options.option_text("argsFile", file_text);
  if (has_args && has_file) {
    error = "use only one of --args and --args-file.";
    return false;
  }
  std::string text;
  out = JsonValue::object();
  if (has_args) {
    text = args_text;
  } else if (has_file) {
    if (file_text == "-") {
      std::string line;
      while (std::getline(std::cin, line)) {
        text += line;
        text.push_back('\n');
      }
    } else if (!gda::cli::platform::fs_read_file(file_text, text, error)) {
      error = "cannot read --args-file: " + file_text;
      return false;
    }
    if (!has_args && text.empty()) {
      error = "cannot read --args-file: " + file_text;
      return false;
    }
  } else {
    return true;
  }
  JsonValue parsed;
  std::string parse_error;
  if (!gda::cli::model::parse_json(text, parsed, parse_error)) {
    if (has_args) {
      error = "--args is not valid JSON.";
    } else {
      error = "--args-file does not contain valid JSON: " + file_text;
    }
    return false;
  }
  if (!parsed.is_object()) {
    error = "tool arguments must be a JSON object.";
    return false;
  }
  out = std::move(parsed);
  return true;
}

std::vector<services::gcp::RequestParam> encode_params(const JsonValue& args) {
  std::vector<services::gcp::RequestParam> params;
  for (const JsonValue::Member& member : args.members()) {
    services::gcp::RequestParam param;
    param.key = member.first;
    if (member.second.is_string()) {
      param.value = member.second.as_string();
    } else {
      param.value = member.second.dump_compact();
    }
    params.push_back(param);
  }
  return params;
}

std::string args_json(const JsonValue& args) { return args.dump_compact(); }

}  // namespace

int tool_call(const CommandContext& context, const std::vector<std::string>& positional,
              const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  std::string category;
  std::string tags;
  std::vector<std::string> tag_values;
  if (options.option_text("category", category) || options.option_text("tagsText", tags) ||
      !options.texts("--tag").empty()) {
    return report_failure(context, "tool.call",
                          "--category, --tags and --tag apply to the search and tools list commands.",
                          std::string(), 3, false, true);
  }
  if (positional.size() != 1) {
    return report_failure(context, "tool.call", "call requires exactly one <tool> argument.", std::string(), 3,
                          false, true);
  }
  const std::string tool = positional[0];
  JsonValue args;
  std::string error;
  if (!load_arguments(context, args, error)) {
    return report_failure(context, "tool.call", error, std::string(), 3, false, true);
  }
  const bool confirmed = options.boolean("--confirm");
  if (confirmed) args.set("confirm", JsonValue::boolean(true));

  const target::TargetResult resolution =
      target::resolve_native_target(selector_from(options), context.targets, context.cwd, context.plugin_root);
  if (!resolution.ok) {
    return report_failure(context, "tool.call", resolution.failure.message, resolution.failure.suggestion,
                          resolution.failure.exit_code, false, true);
  }
  if (!resolution.target.has_endpoint) {
    return report_failure(context, "tool.call",
                          "no native IPC endpoint is available for this instance; pass --socket or --id from "
                          "'gda editor list'.",
                          std::string(), 2, false, true);
  }
  const std::string identity = native_identity(resolution.target);
  const std::string risk = tool_risk(tool);
  const std::string target_label =
      !resolution.target.instance_id.empty()
          ? "instance:" + resolution.target.instance_id
          : "port:" + std::to_string(resolution.target.port);
  if (risk == "high" || confirmed) {
    error_line(confirmation_text("tool.call", tool, target_label, risk, args_json(args), 0));
    if (!confirmed) {
      JsonValue details = JsonValue::object();
      details.set("command", JsonValue::string("tool.call"));
      details.set("tool", JsonValue::string(tool));
      details.set("target", JsonValue::string(target_label));
      details.set("risk", JsonValue::string(risk));
      details.set("args", args);
      const model::JsonValue* details_ptr = &details;
      const model::JsonValue envelope = model::failure_envelope(
          "tool.call", model::ExitCode::kConfirmationRequired,
          "gda tool.call " + tool + " requires --confirm; no tool call was sent.", false,
          "review the tool, target, risk and arguments above, then re-run with --confirm.", details_ptr,
          model::EnvelopeMeta());
      std::string text = model::render_json(envelope, context.pretty);
      text.push_back('\n');
      gda::cli::platform::write_stdout(text);
      return 4;
    }
  }
  const bool wait_for_terminal = options.boolean("--call-wait");
  const bool progress = options.boolean("--progress");
  if (progress && !wait_for_terminal) error_line("progress is not available without --call-wait");

  NativeCall call = native_tool_call(resolution.target.endpoint, tool, encode_params(args), identity,
                                      request_timeout_millis(options), factory);
  if (!call.ok) {
    return report_failure(context, "tool.call", call.message, call.suggestion, call.exit_code,
                          call.request_sent, true);
  }
  if (wait_for_terminal) {
    const std::int64_t deadline =
        gda::cli::platform::clock_monotonic_millis() + request_timeout_millis(options);
    while (true) {
      const JsonValue* task = call.result.find("task_id");
      const JsonValue* state = call.result.find("state");
      const std::string task_id = task != nullptr && task->is_string() ? task->as_string() : std::string();
      const std::string state_text = state != nullptr && state->is_string() ? state->as_string() : std::string();
      const bool terminal = state_text == "succeeded" || state_text == "failed" || state_text == "cancelled" ||
                            state_text == "interrupted" || state_text == "expired" || state_text == "not_found";
      if (task_id.empty() || terminal) break;
      if (progress) {
        error_line("{\"kind\":\"progress\",\"task_id\":\"" + task_id + "\",\"state\":\"" + state_text +
                   "\"}");
      }
      if (gda::cli::platform::clock_monotonic_millis() >= deadline) break;
      gda::cli::platform::sleep_millis(250);
      const NativeCall polled = native_call(resolution.target.endpoint, "task.get",
                                            {{"task_id", task_id, ""}}, identity, 5000, factory);
      if (!polled.ok) break;
      call.result = polled.result;
      const JsonValue* payload = call.result.find("result");
      if (payload != nullptr) {
        if (payload->is_string()) {
          JsonValue parsed;
          std::string error;
          if (gda::cli::model::parse_json(payload->as_string(), parsed, error)) {
            call.result = std::move(parsed);
            continue;
          }
        }
        call.result = *payload;
      }
    }
  }
  write_payload(context, call.result, "tool.call", true);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
