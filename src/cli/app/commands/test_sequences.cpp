#include "app/commands/test_sequences.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/commands/helpers.hpp"
#include "app/native.hpp"
#include "app/output.hpp"
#include "model/envelope.hpp"
#include "model/exit_codes.hpp"
#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "services/gcp/request.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

constexpr int kTaskPollIntervalMillis = 250;
constexpr int kDefaultRunTimeoutMillis = 300000;
constexpr int kDefaultWatchTimeoutMillis = 60000;
constexpr int kDefaultCallTimeoutMillis = 30000;
constexpr double kMaxWatchIntervalMillis = 1000.0;

std::string string_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = value.find(key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

double number_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = value.find(key);
  if (field == nullptr || !field->is_number()) return 0.0;
  return field->as_number();
}

std::string integer_text(double value) { return std::to_string(static_cast<long long>(value)); }

bool flag_text(const spec::OptionsView& options, std::string_view name, std::string& out) {
  std::string text;
  if (!options.text(name, text) || text.empty()) return false;
  out = text;
  return true;
}

bool parse_integer_text(const std::string& text, double& out) {
  if (text.empty()) return false;
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  if (end == nullptr || *end != '\0') return false;
  if (!std::isfinite(value)) return false;
  if (std::floor(value) != value) return false;
  out = value;
  return true;
}

bool timeout_millis(const spec::OptionsView& options, int& out) {
  std::string text;
  if (!flag_text(options, "--timeout", text) && !options.option_text("timeoutText", text)) return false;
  char* end = nullptr;
  const double seconds = std::strtod(text.c_str(), &end);
  if (end == nullptr || *end != '\0' || !(seconds > 0.0)) return false;
  out = static_cast<int>(seconds * 1000.0);
  return true;
}

bool apply_common_args(const spec::OptionsView& options, JsonValue& args, std::string& error) {
  std::string label;
  if (flag_text(options, "--label", label)) args.set("label", JsonValue::string(label));
  if (options.boolean("--changed")) args.set("changed_only", JsonValue::boolean(true));
  if (options.boolean("--failed-first")) args.set("failed_first", JsonValue::boolean(true));
  std::string shard;
  if (flag_text(options, "--shard", shard)) {
    const std::string malformed =
        "--shard must look like index/count (0 <= index < count), got: " + shard;
    const std::size_t slash = shard.find('/');
    if (slash == std::string::npos) {
      error = malformed;
      return false;
    }
    const std::string index_text = shard.substr(0, slash);
    const std::string remainder = shard.substr(slash + 1);
    const std::string count_text = remainder.substr(0, remainder.find('/'));
    double index_value = 0.0;
    double count_value = 0.0;
    if (!parse_integer_text(index_text, index_value) || !parse_integer_text(count_text, count_value) ||
        !(count_value > 0.0) || index_value < 0.0 || index_value >= count_value) {
      error = malformed;
      return false;
    }
    args.set("shard_index", JsonValue::number(index_value));
    args.set("shard_count", JsonValue::number(count_value));
  }
  double retries = 0.0;
  if (options.number("--retries", retries)) {
    if (retries < 0.0 || std::floor(retries) != retries) {
      error = "--retries must be a non-negative integer";
      return false;
    }
    args.set("retries", JsonValue::number(retries));
  }
  int budget = 0;
  if (timeout_millis(options, budget)) args.set("timeout_ms", JsonValue::number(static_cast<double>(budget)));
  return true;
}

bool read_arguments(const spec::OptionsView& options, JsonValue& out, std::string& error) {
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
      if (!gda::cli::platform::read_stdin_all(text, error)) {
        error = "cannot read --args-file - from stdin.";
        return false;
      }
    } else if (!gda::cli::platform::fs_read_file(file_text, text, error)) {
      error = "cannot read --args-file: " + file_text;
      return false;
    }
  } else {
    return true;
  }
  JsonValue parsed;
  std::string parse_error;
  if (!gda::cli::model::parse_json(text, parsed, parse_error)) {
    error = "tool arguments is not valid JSON";
    return false;
  }
  if (!parsed.is_object()) {
    error = "tool arguments must be a JSON object.";
    return false;
  }
  out = std::move(parsed);
  return true;
}

JsonValue normalize_test_summary(const JsonValue& payload) {
  const JsonValue empty_record = JsonValue::object();
  const JsonValue& record = payload.is_object() ? payload : empty_record;
  JsonValue cases = JsonValue::array();
  long long total = 0;
  long long passed = 0;
  long long failed = 0;
  long long skipped = 0;
  const JsonValue* raw_cases = record.find("cases");
  if (raw_cases != nullptr && raw_cases->is_array()) {
    std::size_t position = 0;
    for (const JsonValue& raw : raw_cases->items()) {
      ++position;
      const JsonValue empty_entry = JsonValue::object();
      const JsonValue& entry = raw.is_object() ? raw : empty_entry;
      std::string name = string_member(entry, "name");
      if (name.empty()) name = "case_" + std::to_string(position);
      const JsonValue* status_field = entry.find("status");
      const std::string status =
          status_field != nullptr && status_field->is_string() ? status_field->as_string() : std::string("pass");
      JsonValue item = JsonValue::object();
      item.set("name", JsonValue::string(name));
      item.set("status", JsonValue::string(status));
      item.set("message", JsonValue::string(string_member(entry, "message")));
      item.set("duration_ms", JsonValue::number(number_member(entry, "duration_ms")));
      cases.push(item);
      ++total;
      if (status == "pass") {
        ++passed;
      } else if (status == "fail") {
        ++failed;
      } else if (status == "skip") {
        ++skipped;
      }
    }
  }
  const JsonValue* summary = record.find("summary");
  if (summary != nullptr && summary->is_object()) {
    const JsonValue* field = summary->find("total");
    if (field != nullptr && field->is_number()) total = static_cast<long long>(field->as_number());
    field = summary->find("passed");
    if (field != nullptr && field->is_number()) passed = static_cast<long long>(field->as_number());
    field = summary->find("failed");
    if (field != nullptr && field->is_number()) failed = static_cast<long long>(field->as_number());
    field = summary->find("skipped");
    if (field != nullptr && field->is_number()) skipped = static_cast<long long>(field->as_number());
  }
  JsonValue out = JsonValue::object();
  out.set("total", JsonValue::number(static_cast<double>(total)));
  out.set("passed", JsonValue::number(static_cast<double>(passed)));
  out.set("failed", JsonValue::number(static_cast<double>(failed)));
  out.set("skipped", JsonValue::number(static_cast<double>(skipped)));
  out.set("cases", cases);
  return out;
}

std::string xml_escape(std::string_view text) {
  std::string out;
  for (const char ch : text) {
    switch (ch) {
      case '&':
        out += "&amp;";
        break;
      case '<':
        out += "&lt;";
        break;
      case '>':
        out += "&gt;";
        break;
      case '"':
        out += "&quot;";
        break;
      case '\'':
        out += "&apos;";
        break;
      default:
        out.push_back(ch);
        break;
    }
  }
  return out;
}

std::string fixed_seconds(double milliseconds) {
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%.3f", milliseconds / 1000.0);
  return std::string(buffer);
}

std::string junit_xml(const std::string& label, const JsonValue& summary) {
  const std::string name = xml_escape(label.empty() ? std::string("gda.test") : label);
  std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
  out += "<testsuite name=\"" + name + "\" tests=\"" + integer_text(number_member(summary, "total")) +
         "\" failures=\"" + integer_text(number_member(summary, "failed")) + "\" skipped=\"" +
         integer_text(number_member(summary, "skipped")) + "\" errors=\"0\">\n";
  const JsonValue* cases = summary.find("cases");
  if (cases != nullptr && cases->is_array()) {
    for (const JsonValue& entry : cases->items()) {
      out += "  <testcase name=\"" + xml_escape(string_member(entry, "name")) + "\" classname=\"" + name +
             "\" time=\"" + fixed_seconds(number_member(entry, "duration_ms")) + "\"";
      const std::string status = string_member(entry, "status");
      if (status == "fail") {
        std::string message = string_member(entry, "message");
        if (message.empty()) message = "assertion failed";
        out += "><failure message=\"" + xml_escape(message) + "\"/></testcase>\n";
      } else if (status == "skip") {
        std::string message = string_member(entry, "message");
        if (message.empty()) message = "skipped";
        out += "><skipped message=\"" + xml_escape(message) + "\"/></testcase>\n";
      } else {
        out += "/>\n";
      }
    }
  }
  out += "</testsuite>\n";
  return out;
}

bool write_junit(const spec::OptionsView& options, const JsonValue& summary, std::string& path,
                 std::string& error) {
  path.clear();
  std::string file;
  if (!flag_text(options, "--junit", file)) return true;
  std::string label;
  flag_text(options, "--label", label);
  const std::string text = junit_xml(label, summary);
  if (!gda::cli::platform::fs_write_file(file, text, error)) return false;
  path = file;
  return true;
}

JsonValue coverage_of(const JsonValue& payload, bool enabled) {
  if (!enabled) return JsonValue::null_value();
  const JsonValue* coverage = payload.is_object() ? payload.find("coverage") : nullptr;
  if (coverage == nullptr) return JsonValue::null_value();
  return *coverage;
}

void write_progress(const spec::OptionsView& options, const std::string& command, const std::string& message,
                    const std::string& task_id) {
  if (!options.boolean("--progress") && !options.boolean("--detach")) return;
  JsonValue line = JsonValue::object();
  line.set("kind", JsonValue::string("progress"));
  line.set("command", JsonValue::string(command));
  line.set("message", JsonValue::string(message));
  line.set("task_id", JsonValue::string(task_id));
  std::string text = line.dump_compact();
  text.push_back('\n');
  gda::cli::platform::write_stderr(text);
}

std::vector<services::gcp::RequestParam> encode_arguments(const JsonValue& args, bool confirm) {
  std::vector<services::gcp::RequestParam> params;
  if (args.is_object()) {
    for (const JsonValue::Member& member : args.members()) {
      services::gcp::RequestParam param;
      param.key = member.first;
      if (member.second.is_null()) {
        param.value.clear();
      } else if (member.second.is_string()) {
        param.value = member.second.as_string();
      } else {
        param.value = member.second.dump_compact();
      }
      params.push_back(param);
    }
  }
  if (confirm) {
    services::gcp::RequestParam confirm_param;
    confirm_param.key = "confirm";
    confirm_param.value = "true";
    params.push_back(confirm_param);
  }
  return params;
}

JsonValue as_object(const JsonValue& value) {
  if (value.is_object()) return value;
  return JsonValue::object();
}

JsonValue parsed_payload(const JsonValue& value) {
  JsonValue current = value;
  for (int depth = 0; depth < 4 && current.is_string(); ++depth) {
    JsonValue parsed;
    std::string error;
    if (!gda::cli::model::parse_json(current.as_string(), parsed, error)) return current;
    current = std::move(parsed);
  }
  return current;
}

bool terminal_task_state(const std::string& state) {
  return state == "succeeded" || state == "success" || state == "completed" || state == "complete" ||
         state == "failed" || state == "error" || state == "cancelled" || state == "canceled" ||
         state == "interrupted";
}

struct ToolOutcome {
  bool abort = false;
  bool ok = false;
  int exit_code = 1;
  bool request_sent = false;
  std::string message;
  std::string suggestion;
  JsonValue payload = JsonValue::null_value();
  std::string task_id;
  std::string state;
};

ToolOutcome poll_task(const CommandContext& context, const target::ResolvedTarget& resolved,
                      const std::string& command, ToolOutcome outcome, std::int64_t deadline_millis,
                      const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  const std::string identity = native_identity(resolved);
  for (;;) {
    std::vector<services::gcp::RequestParam> params;
    services::gcp::RequestParam task_param;
    task_param.key = "task_id";
    task_param.value = outcome.task_id;
    params.push_back(task_param);
    services::gcp::RequestParam generation_param;
    generation_param.key = "generation";
    generation_param.value = "0";
    params.push_back(generation_param);
    const NativeCall polled = native_call(resolved.endpoint, "task.get", params, identity,
                                          request_timeout_millis(options), factory);
    if (!polled.ok) {
      outcome.abort = true;
      outcome.message = polled.message;
      outcome.suggestion = polled.suggestion;
      outcome.exit_code = polled.exit_code;
      outcome.request_sent = polled.request_sent;
      return outcome;
    }
    const JsonValue record = as_object(parsed_payload(polled.result));
    outcome.state = string_member(record, "state");
    const JsonValue* result = record.find("result");
    if (result != nullptr) outcome.payload = parsed_payload(*result);
    write_progress(options, command, outcome.state + " " + integer_text(number_member(record, "progress")),
                   outcome.task_id);
    if (terminal_task_state(outcome.state)) {
      const bool succeeded = outcome.state == "succeeded" || outcome.state == "success" ||
                             outcome.state == "completed" || outcome.state == "complete";
      outcome.ok = succeeded && number_member(record, "error") == 0.0;
      outcome.exit_code = outcome.ok ? 0 : 1;
      return outcome;
    }
    if (gda::cli::platform::clock_now_millis() >= deadline_millis) {
      outcome.abort = true;
      outcome.message = "test task " + outcome.task_id + " did not finish before the timeout.";
      outcome.suggestion = "increase --timeout, or re-run with --detach and poll the task with 'gda job status'.";
      outcome.exit_code = 2;
      outcome.request_sent = true;
      return outcome;
    }
    gda::cli::platform::sleep_millis(kTaskPollIntervalMillis);
  }
}

ToolOutcome invoke_call(const CommandContext& context, const target::ResolvedTarget& resolved,
                        const std::string& command, const std::string& tool, const JsonValue& args, bool confirm,
                        bool poll, std::int64_t deadline_millis, bool announce, const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  const std::string identity = native_identity(resolved);
  ToolOutcome outcome;
  const NativeCall call = native_tool_call(resolved.endpoint, tool, encode_arguments(args, confirm), identity,
                                           request_timeout_millis(options), factory);
  const std::string started_task_id = call.ok ? string_member(call.result, "task_id") : std::string();
  if (announce) write_progress(options, command, tool + " started", started_task_id);
  if (!call.ok) {
    outcome.abort = true;
    outcome.message = call.message;
    outcome.suggestion = call.suggestion;
    outcome.exit_code = call.exit_code;
    outcome.request_sent = call.request_sent;
    return outcome;
  }
  const JsonValue record = as_object(call.result);
  outcome.task_id = string_member(record, "task_id");
  const bool has_status = record.find("status") != nullptr;
  const bool pending = record.find("state") != nullptr && record.find("generation") != nullptr &&
                       !outcome.task_id.empty();
  if (pending) {
    outcome.state = "pending";
    if (!poll) {
      outcome.ok = true;
      outcome.exit_code = 0;
      return outcome;
    }
    return poll_task(context, resolved, command, outcome, deadline_millis, factory);
  }
  outcome.ok = true;
  outcome.exit_code = 0;
  outcome.state = has_status ? string_member(record, "status") : std::string("ok");
  if (has_status) {
    const JsonValue* payload = record.find("payload");
    outcome.payload = payload != nullptr ? parsed_payload(*payload) : JsonValue::null_value();
  } else {
    outcome.payload = call.result;
  }
  return outcome;
}

int emit_result(const CommandContext& context, const std::string& command, JsonValue data, bool ok,
                const std::string& instance_id, const std::string& task_id) {
  JsonValue meta = JsonValue::object();
  meta.set("instance_id", JsonValue::string(instance_id));
  meta.set("task_id", JsonValue::string(task_id));
  JsonValue envelope = JsonValue::object();
  envelope.set("schema_version", JsonValue::number(1));
  envelope.set("ok", JsonValue::boolean(ok));
  envelope.set("command", JsonValue::string(command));
  envelope.set("data", std::move(data));
  envelope.set("error", JsonValue::null_value());
  envelope.set("meta", meta);
  envelope.set("warnings", JsonValue::array());
  write_payload(context, std::move(envelope), command, ok);
  return ok ? 0 : 1;
}

int refuse_without_confirmation(const CommandContext& context, const std::string& command, const std::string& tool,
                                const std::string& target, const std::string& args_json) {
  error_line("confirm " + command + ": tool=" + tool + " target=" + target + " risk=high args=" + args_json);
  JsonValue details = JsonValue::object();
  details.set("command", JsonValue::string(command));
  details.set("tool", JsonValue::string(tool));
  details.set("target", JsonValue::string(target));
  details.set("risk", JsonValue::string("high"));
  details.set("args", JsonValue::string(args_json));
  const JsonValue* details_ptr = &details;
  const JsonValue envelope = model::failure_envelope(
      command, model::ExitCode::kConfirmationRequired,
      "gda " + command + " requires --confirm; no tool call was sent.", false,
      "review the tool, target, risk and arguments above, then re-run with --confirm.", details_ptr,
      model::EnvelopeMeta());
  std::string text = model::render_json(envelope, context.pretty);
  text.push_back('\n');
  gda::cli::platform::write_stdout(text);
  return 4;
}

std::string target_label(const std::string& identity) {
  return identity.empty() ? std::string("native-ipc") : "instance:" + identity;
}

std::int64_t run_deadline(const spec::OptionsView& options) {
  int budget = kDefaultRunTimeoutMillis;
  int configured = 0;
  if (timeout_millis(options, configured)) budget = configured;
  return gda::cli::platform::clock_now_millis() + budget;
}

int finish_tests(const CommandContext& context, const std::string& command, const target::ResolvedTarget& resolved,
                 JsonValue args, bool confirm, const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  const std::string identity = native_identity(resolved);
  const bool detach = options.boolean("--detach");
  const ToolOutcome outcome = invoke_call(context, resolved, command, "run_gdscript_tests", args, confirm, !detach,
                                          run_deadline(options), true, factory);
  if (outcome.abort) {
    return report_failure(context, command, outcome.message, outcome.suggestion, outcome.exit_code,
                          outcome.request_sent, false);
  }
  const JsonValue summary = normalize_test_summary(outcome.payload);
  std::string junit_path;
  std::string write_error;
  if (!write_junit(options, summary, junit_path, write_error)) {
    return report_failure(context, command, "cannot write --junit: " + write_error, std::string(), 1, true, false);
  }
  const bool failed = number_member(summary, "failed") > 0.0 || outcome.state == "failed";
  const bool ok = !failed && outcome.ok;
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(identity));
  data.set("task_id", JsonValue::string(outcome.task_id));
  data.set("state", JsonValue::string(outcome.state));
  data.set("detached", JsonValue::boolean(detach));
  data.set("summary", summary);
  data.set("junit_path", JsonValue::string(junit_path));
  data.set("coverage", coverage_of(outcome.payload, options.boolean("--coverage")));
  data.set("request_id", JsonValue::string(""));
  return emit_result(context, command, std::move(data), ok, identity, outcome.task_id);
}

int run_list(const CommandContext& context, const target::ResolvedTarget& resolved, const ChannelFactory& factory) {
  const std::string identity = native_identity(resolved);
  JsonValue args = JsonValue::object();
  args.set("action", JsonValue::string("list"));
  args.set("kind", JsonValue::string("tests"));
  const ToolOutcome outcome =
      invoke_call(context, resolved, "test.list", "resource_query", args, false, false, 0, false, factory);
  if (outcome.abort) {
    return report_failure(context, "test.list", outcome.message, outcome.suggestion, outcome.exit_code,
                          outcome.request_sent, false);
  }
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(identity));
  data.set("suites", outcome.payload);
  return emit_result(context, "test.list", std::move(data), outcome.ok, identity, outcome.task_id);
}

int run_status(const CommandContext& context, const std::vector<std::string>& positional,
               const target::ResolvedTarget& resolved, const ChannelFactory& factory) {
  if (positional.empty() || positional[0].empty()) {
    return report_failure(context, "test.status", "test status requires a <run-id>", std::string(), 3, false, true);
  }
  const std::string identity = native_identity(resolved);
  const std::string run_id = positional[0];
  JsonValue args = JsonValue::object();
  args.set("action", JsonValue::string("status"));
  args.set("task_id", JsonValue::string(run_id));
  const ToolOutcome outcome =
      invoke_call(context, resolved, "test.status", "run_gdscript_tests", args, false, false, 0, false, factory);
  if (outcome.abort) {
    return report_failure(context, "test.status", outcome.message, outcome.suggestion, outcome.exit_code,
                          outcome.request_sent, false);
  }
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(identity));
  data.set("task_id", JsonValue::string(run_id));
  data.set("result", outcome.payload);
  return emit_result(context, "test.status", std::move(data), outcome.ok, identity, run_id);
}

int run_tests(const CommandContext& context, const std::vector<std::string>& positional,
              const target::ResolvedTarget& resolved, const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  JsonValue args;
  std::string error;
  if (!read_arguments(options, args, error)) {
    return report_failure(context, "test.run", error, std::string(), 3, false, true);
  }
  if (!apply_common_args(options, args, error)) {
    return report_failure(context, "test.run", error, std::string(), 3, false, true);
  }
  if (!positional.empty() && !positional[0].empty()) args.set("suite", JsonValue::string(positional[0]));
  std::string text;
  if (flag_text(options, "--directory", text)) args.set("directory", JsonValue::string(text));
  if (flag_text(options, "--pattern", text)) args.set("pattern", JsonValue::string(text));
  return finish_tests(context, "test.run", resolved, std::move(args), false, factory);
}

int run_script(const CommandContext& context, const target::ResolvedTarget& resolved, const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  std::string source;
  JsonValue tests = JsonValue::null_value();
  if (flag_text(options, "--source", source)) {
    JsonValue parsed;
    std::string parse_error;
    if (!gda::cli::model::parse_json(source, parsed, parse_error)) {
      return report_failure(context, "test.script", "--source is not valid JSON", std::string(), 3, false, true);
    }
    tests = std::move(parsed);
  } else {
    JsonValue payload;
    std::string error;
    if (!read_arguments(options, payload, error)) {
      return report_failure(context, "test.script", error, std::string(), 3, false, true);
    }
    const JsonValue* member = payload.find("tests");
    tests = member != nullptr ? *member : payload;
  }
  JsonValue args = JsonValue::object();
  args.set("tests", tests);
  std::string error;
  if (!apply_common_args(options, args, error)) {
    return report_failure(context, "test.script", error, std::string(), 3, false, true);
  }
  return finish_tests(context, "test.script", resolved, std::move(args), false, factory);
}

int run_scenario(const CommandContext& context, const target::ResolvedTarget& resolved, const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  const std::string identity = native_identity(resolved);
  const bool detach = options.boolean("--detach");
  JsonValue args;
  std::string error;
  if (!read_arguments(options, args, error)) {
    return report_failure(context, "test.scenario", error, std::string(), 3, false, true);
  }
  args.set("action", JsonValue::string("sequence"));
  if (!apply_common_args(options, args, error)) {
    return report_failure(context, "test.scenario", error, std::string(), 3, false, true);
  }
  const bool confirmed = options.boolean("--confirm");
  if (!confirmed) {
    return refuse_without_confirmation(context, "test.scenario", "game_input", target_label(identity),
                                       args.dump_compact());
  }
  const ToolOutcome outcome = invoke_call(context, resolved, "test.scenario", "game_input", args, true, !detach,
                                          run_deadline(options), true, factory);
  if (outcome.abort) {
    return report_failure(context, "test.scenario", outcome.message, outcome.suggestion, outcome.exit_code,
                          outcome.request_sent, false);
  }
  JsonValue errors_args = JsonValue::object();
  errors_args.set("action", JsonValue::string("errors"));
  errors_args.set("limit", JsonValue::number(50));
  const ToolOutcome errors =
      invoke_call(context, resolved, "test.scenario", "get_debugger_stream", errors_args, false, true,
                  gda::cli::platform::clock_now_millis() + kDefaultCallTimeoutMillis, false, factory);
  if (errors.abort) {
    return report_failure(context, "test.scenario", errors.message, errors.suggestion, errors.exit_code,
                          errors.request_sent, false);
  }
  const bool has_errors = errors.payload.is_object() && errors.payload.find("errors") != nullptr;
  std::string label;
  if (!flag_text(options, "--label", label)) label = "scenario";
  JsonValue summary = JsonValue::object();
  summary.set("total", JsonValue::number(1));
  summary.set("passed", JsonValue::number(has_errors ? 0.0 : 1.0));
  summary.set("failed", JsonValue::number(has_errors ? 1.0 : 0.0));
  summary.set("skipped", JsonValue::number(0));
  JsonValue cases = JsonValue::array();
  JsonValue item = JsonValue::object();
  item.set("name", JsonValue::string(label));
  item.set("status", JsonValue::string(has_errors ? "fail" : "pass"));
  item.set("message", JsonValue::string(""));
  item.set("duration_ms", JsonValue::number(0));
  cases.push(item);
  summary.set("cases", cases);
  std::string junit_path;
  std::string write_error;
  if (!write_junit(options, summary, junit_path, write_error)) {
    return report_failure(context, "test.scenario", "cannot write --junit: " + write_error, std::string(), 1, true,
                          false);
  }
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(identity));
  data.set("task_id", JsonValue::string(outcome.task_id));
  data.set("summary", summary);
  data.set("junit_path", JsonValue::string(junit_path));
  data.set("coverage", coverage_of(outcome.payload, options.boolean("--coverage")));
  data.set("request_id", JsonValue::string(""));
  const bool ok = outcome.ok && !has_errors;
  return emit_result(context, "test.scenario", std::move(data), ok, identity, outcome.task_id);
}

int run_watch(const CommandContext& context, const target::ResolvedTarget& resolved, const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  const std::string identity = native_identity(resolved);
  const bool detach = options.boolean("--detach");
  int timeout_limit = kDefaultWatchTimeoutMillis;
  int configured = 0;
  if (timeout_millis(options, configured)) timeout_limit = configured;
  const std::int64_t deadline = gda::cli::platform::clock_now_millis() + timeout_limit;
  double interval_millis = kMaxWatchIntervalMillis;
  std::string interval_text;
  if (flag_text(options, "--interval", interval_text) || options.option_text("intervalText", interval_text)) {
    char* end = nullptr;
    const double seconds = std::strtod(interval_text.c_str(), &end);
    if (end != nullptr && *end == '\0' && std::isfinite(seconds)) {
      interval_millis = seconds * 1000.0;
      if (interval_millis < 0.0) interval_millis = 0.0;
      if (interval_millis > kMaxWatchIntervalMillis) interval_millis = kMaxWatchIntervalMillis;
    }
  }
  int rounds = 0;
  bool have_last = false;
  ToolOutcome last;
  last.ok = true;
  while (gda::cli::platform::clock_now_millis() < deadline) {
    ++rounds;
    JsonValue args = JsonValue::object();
    args.set("action", JsonValue::string("status"));
    last = invoke_call(context, resolved, "test.watch", "get_game_state", args, false, true, deadline, false, factory);
    write_progress(options, "test.watch", "poll " + std::to_string(rounds), last.task_id);
    have_last = true;
    if (!last.task_id.empty() && detach) break;
    if (last.abort) break;
    gda::cli::platform::sleep_millis(static_cast<std::int64_t>(interval_millis));
  }
  if (last.abort) {
    return report_failure(context, "test.watch", last.message, last.suggestion, last.exit_code, last.request_sent,
                          false);
  }
  const JsonValue summary = normalize_test_summary(last.payload);
  std::string junit_path;
  std::string write_error;
  if (!write_junit(options, summary, junit_path, write_error)) {
    return report_failure(context, "test.watch", "cannot write --junit: " + write_error, std::string(), 1, true,
                          false);
  }
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(identity));
  data.set("task_id", JsonValue::string(last.task_id));
  data.set("detached", JsonValue::boolean(detach));
  data.set("rounds", JsonValue::number(rounds));
  data.set("summary", summary);
  data.set("junit_path", JsonValue::string(junit_path));
  data.set("coverage", coverage_of(last.payload, options.boolean("--coverage")));
  const bool ok = !have_last || last.ok;
  return emit_result(context, "test.watch", std::move(data), ok, identity, last.task_id);
}

}  // namespace

int test_sequence(const CommandContext& context, const std::string& sub, const std::vector<std::string>& positional,
                  const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  const std::string command = "test." + sub;
  if (sub != "run" && sub != "script" && sub != "watch" && sub != "scenario" && sub != "status" && sub != "list") {
    return report_failure(context, command,
                          "unknown test subcommand: use run, script, scenario, watch, list, or status",
                          std::string(), 3, false, true);
  }
  const target::TargetResult resolution =
      target::resolve_native_target(selector_from(options), context.targets, context.cwd, context.plugin_root);
  if (!resolution.ok) {
    return report_failure(context, command, resolution.failure.message, resolution.failure.suggestion,
                          resolution.failure.exit_code, false, true);
  }
  if (!resolution.target.has_endpoint) {
    return report_failure(context, command,
                          "no native IPC endpoint is available for this instance; pass --socket or --id from "
                          "'gda editor list'.",
                          std::string(), 2, false, true);
  }
  if (sub == "list") return run_list(context, resolution.target, factory);
  if (sub == "status") return run_status(context, positional, resolution.target, factory);
  if (sub == "run") return run_tests(context, positional, resolution.target, factory);
  if (sub == "script") return run_script(context, resolution.target, factory);
  if (sub == "scenario") return run_scenario(context, resolution.target, factory);
  return run_watch(context, resolution.target, factory);
}

}  // namespace app
}  // namespace cli
}  // namespace gda
