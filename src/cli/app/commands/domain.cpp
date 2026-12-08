#include "app/commands/domain.hpp"

#include <string>
#include <utility>
#include <vector>

#include "app/commands/debug_sequences.hpp"
#include "app/commands/domain_params.hpp"
#include "app/commands/helpers.hpp"
#include "app/commands/job_sequences.hpp"
#include "app/commands/test_sequences.hpp"
#include "app/native.hpp"
#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "services/gcp/request.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

std::string tool_name(const spec::CommandSpec& command) {
  if (command.tool_count > 0) return std::string(command.tools[0]);
  return command_path(command);
}

std::vector<services::gcp::RequestParam> build_params(const spec::OptionsView& options,
                                                     const spec::CommandSpec& command,
                                                     const std::vector<std::string>& positional) {
  std::vector<services::gcp::RequestParam> params;
  for (std::size_t index = 0; index < command.positional_count; ++index) {
    if (index >= positional.size()) break;
    services::gcp::RequestParam param;
    param.key = std::string(command.positional[index].name);
    param.value = positional[index];
    params.push_back(param);
  }
  for (std::size_t index = 0; index < command.flag_count; ++index) {
    const spec::FlagSpec& flag = command.flags[index];
    std::string key(flag.name.substr(2));
    if (flag.type == spec::FlagType::kBoolean) {
      if (!options.boolean(flag.name)) continue;
      params.push_back({key, "true"});
      continue;
    }
    if (flag.type == spec::FlagType::kNumber) {
      double value = 0.0;
      if (!options.number(flag.name, value)) continue;
      JsonValue number = JsonValue::number(value);
      params.push_back({key, number.dump_compact()});
      continue;
    }
    std::string text;
    if (!options.text(flag.name, text)) continue;
    params.push_back({key, text});
  }
  return params;
}

}  // namespace

int domain_command(const CommandContext& context, const spec::CommandSpec& command, const std::string& sub,
                   const std::vector<std::string>& positional, const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  const std::string path = command_path(command);
  if (command.group == "debug" && sub != "attach" && sub != "eval") {
    return debug_sequence(context, sub, positional, factory);
  }
  if (command.group == "test") return test_sequence(context, sub, positional, factory);
  if (command.group == "job" && sub != "get" && sub != "clean") {
    return job_sequence(context, sub, positional, factory);
  }
  if (path == "job.get" || path == "job.clean") {
    return report_failure(context, path, "job requires list, status, wait, cancel, or logs", std::string(), 3,
                          false, true);
  }
  if (path == "monitor.report") {
    std::string file;
    const bool has_file = options.option_text("file", file) && !file.empty();
    if (positional.empty() && !has_file) {
      return report_failure(context, path, "monitor report requires a <session> or --file <path>",
                            std::string(), 3, false, true);
    }
  }

  const target::TargetResult resolution =
      target::resolve_native_target(selector_from(options), context.targets, context.cwd, context.plugin_root);
  if (!resolution.ok) {
    return report_failure(context, path, resolution.failure.message, resolution.failure.suggestion,
                          resolution.failure.exit_code, false, true);
  }
  if (!resolution.target.has_endpoint) {
    return report_failure(context, path,
                          "no native IPC endpoint is available for this instance; pass --socket or --id from "
                          "'gda editor list'.",
                          std::string(), 2, false, true);
  }
  std::vector<services::gcp::RequestParam> params;
  const DomainMapping* mapping = find_domain_mapping(path);
  std::string tool = tool_name(command);
  if (mapping != nullptr) {
    const std::string override_tool = domain_tool_name(options, *mapping);
    if (!override_tool.empty()) tool = override_tool;
  }
  if (mapping != nullptr) {
    std::string build_error;
    if (!build_domain_params(options, *mapping, positional, params, build_error)) {
      return report_failure(context, path, build_error, "Run gda " + path + " --help for valid arguments.", 3,
                            false, true);
    }
  } else {
    params = build_params(options, command, positional);
  }
  const bool confirmed = options.boolean("--confirm");
  if (command.risk == spec::RiskLevel::kHigh && !confirmed) {
    std::string args_json = "[";
    const std::vector<services::gcp::RequestParam>& preview = params;
    for (std::size_t index = 0; index < preview.size(); ++index) {
      if (index > 0) args_json += ",";
      args_json += "{\"key\":\"" + preview[index].key + "\",\"value\":" + preview[index].value + "}";
    }
    args_json += "]";
    error_line("confirm " + path + ": tool=" + tool + " target=instance:" +
               resolution.target.instance_id + " risk=high args=" + args_json);
    JsonValue details = JsonValue::object();
    details.set("command", JsonValue::string(path));
    details.set("tool", JsonValue::string(tool));
    details.set("target", JsonValue::string("instance:" + resolution.target.instance_id));
    details.set("risk", JsonValue::string("high"));
    details.set("args", JsonValue::string(args_json));
    const model::JsonValue* details_ptr = &details;
    const model::JsonValue envelope = model::failure_envelope(
        path, model::ExitCode::kConfirmationRequired,
        "gda " + path + " requires --confirm; no tool call was sent.", false,
        "review the tool, target, risk and arguments above, then re-run with --confirm.", details_ptr,
        model::EnvelopeMeta());
    std::string text = model::render_json(envelope, context.pretty);
    text.push_back('\n');
    gda::cli::platform::write_stdout(text);
    return 4;
  }

  if (confirmed) params.push_back({"confirm", "true"});
  const NativeCall call = native_tool_call(resolution.target.endpoint, tool, params,
                                      native_identity(resolution.target), request_timeout_millis(options), factory);
  if (!call.ok) {
    return report_failure(context, path, call.message, call.suggestion, call.exit_code, call.request_sent, true);
  }
  write_payload(context, call.result, path, true);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
