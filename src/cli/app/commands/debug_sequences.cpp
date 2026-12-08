#include "app/commands/debug_sequences.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "app/commands/domain.hpp"
#include "app/commands/helpers.hpp"
#include "app/native.hpp"
#include "app/output.hpp"
#include "model/envelope.hpp"
#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "services/gcp/request.hpp"
#include "services/session/session.hpp"
#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

constexpr int kDefaultLimit = 50;
constexpr int kReportLimit = 100;
constexpr double kTraceSchemaVersion = 4;

struct TraceRecord {
  std::string kind;
  std::string tool;
  std::string name;
  std::string error_code;
  std::string retry_of;
  double duration_ms = 0.0;
  double wall_end_ms = 0.0;
  double seq = 0.0;
  double queue_wait_ms = 0.0;
  double dispatch_wait_ms = 0.0;
  double exec_ms = 0.0;
  double serialize_ms = 0.0;
  bool ok = false;
  bool has_ok = false;
};

struct Step {
  std::string name;
  std::string tool;
  bool ok = false;
  std::string status;
  JsonValue result;
  std::string request_id;
  std::string task_id;
  double new_errors_since_last_call = 0.0;
};

struct Runner {
  const services::session::Endpoint* endpoint = nullptr;
  std::string instance_id;
  int timeout_millis = 30000;
  bool confirm = false;
  const ChannelFactory* factory = nullptr;
  bool failed = false;
  int failure_exit_code = 2;
  std::string failure_message;
  std::string failure_suggestion;
};

std::string text_field(const JsonValue& record, std::string_view key) {
  if (!record.is_object()) return std::string();
  const JsonValue* field = record.find(key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

double number_field(const JsonValue& record, std::string_view key) {
  if (!record.is_object()) return 0.0;
  const JsonValue* field = record.find(key);
  if (field == nullptr || !field->is_number()) return 0.0;
  return field->as_number();
}

bool bool_field(const JsonValue& record, std::string_view key, bool& out) {
  if (!record.is_object()) return false;
  const JsonValue* field = record.find(key);
  if (field == nullptr || !field->is_boolean()) return false;
  out = field->as_boolean();
  return true;
}

JsonValue as_record(const JsonValue& value) {
  if (value.is_object()) return value;
  return JsonValue::object();
}

JsonValue native_payload(const JsonValue& display) {
  if (display.is_string()) {
    JsonValue parsed;
    std::string parse_error;
    if (!gda::cli::model::parse_json(display.as_string(), parsed, parse_error)) return JsonValue::object();
    return native_payload(parsed);
  }
  if (!display.is_object()) return JsonValue::object();
  const JsonValue* content = display.find("content");
  if (content != nullptr && content->is_array() && !content->items().empty()) {
    const JsonValue& first = content->items().front();
    if (first.is_object()) {
      const JsonValue* text = first.find("text");
      if (text != nullptr && text->is_string()) {
        JsonValue parsed;
        std::string parse_error;
        if (gda::cli::model::parse_json(text->as_string(), parsed, parse_error)) return as_record(parsed);
      }
    }
  }
  const JsonValue* payload = display.find("payload");
  if (payload != nullptr && !payload->is_null()) return as_record(*payload);
  const JsonValue* result = display.find("result");
  if (result != nullptr && !result->is_null()) return as_record(*result);
  const JsonValue* data = display.find("data");
  if (data != nullptr && !data->is_null()) return as_record(*data);
  return display;
}

JsonValue entries_of(const JsonValue& payload) {
  const JsonValue record = native_payload(payload);
  const char* const kKeys[] = {"entries", "errors", "lines", "output", "items", "result"};
  for (const char* key : kKeys) {
    const JsonValue* field = record.find(key);
    if (field != nullptr && field->is_array()) return *field;
  }
  return JsonValue::array();
}

std::string trim_text(const std::string& text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end) {
    const char ch = text[begin];
    if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') break;
    ++begin;
  }
  while (end > begin) {
    const char ch = text[end - 1];
    if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') break;
    --end;
  }
  return text.substr(begin, end - begin);
}

bool ends_with_png(const std::string& text) {
  if (text.size() < 4) return false;
  return lower_text(text.substr(text.size() - 4)) == ".png";
}

std::string png_path(const std::string& pathname) {
  const std::string trimmed = trim_text(pathname);
  if (trimmed.empty()) return std::string();
  if (ends_with_png(trimmed)) return trimmed;
  return trimmed + ".png";
}

std::vector<std::string> list_trace_files(const std::string& directory) {
  std::vector<std::string> files;
  std::string error;
  std::vector<std::string> entries;
  if (!gda::cli::platform::fs_list_directory(directory, entries, error)) return files;
  const std::string suffix = ".jsonl";
  for (const std::string& entry : entries) {
    if (entry.size() < suffix.size()) continue;
    if (entry.compare(entry.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
    files.push_back(gda::cli::platform::path_join(directory, entry));
  }
  return files;
}

void read_trace_lines(const std::string& file, std::vector<TraceRecord>& out) {
  std::string text;
  std::string read_error;
  if (!gda::cli::platform::fs_read_file(file, text, read_error)) return;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t end = text.find('\n', start);
    std::string line = end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty()) {
      JsonValue parsed;
      std::string parse_error;
      if (gda::cli::model::parse_json(line, parsed, parse_error) && parsed.is_object()) {
        TraceRecord record;
        record.kind = text_field(parsed, "kind");
        record.tool = text_field(parsed, "tool");
        record.name = text_field(parsed, "name");
        record.error_code = text_field(parsed, "error_code");
        record.retry_of = text_field(parsed, "retry_of");
        record.duration_ms = number_field(parsed, "duration_ms");
        record.wall_end_ms = number_field(parsed, "wall_end_ms");
        record.seq = number_field(parsed, "seq");
        record.queue_wait_ms = number_field(parsed, "queue_wait_ms");
        record.dispatch_wait_ms = number_field(parsed, "dispatch_wait_ms");
        record.exec_ms = number_field(parsed, "exec_ms");
        record.serialize_ms = number_field(parsed, "serialize_ms");
        record.has_ok = bool_field(parsed, "ok", record.ok);
        out.push_back(std::move(record));
      }
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
}

std::vector<TraceRecord> read_trace_records(const CommandContext& context) {
  std::vector<TraceRecord> records;
  for (const std::string& file :
       list_trace_files(gda::cli::platform::path_join(context.plugin_root, "cli/traces"))) {
    read_trace_lines(file, records);
  }
  const std::string projects = gda::cli::platform::path_join(context.plugin_root, "projects");
  std::vector<std::string> entries;
  std::string list_error;
  if (gda::cli::platform::fs_list_directory(projects, entries, list_error)) {
    for (const std::string& entry : entries) {
      const std::string directory =
          gda::cli::platform::path_join(gda::cli::platform::path_join(projects, entry), "traces");
      for (const std::string& file : list_trace_files(directory)) read_trace_lines(file, records);
    }
  }
  std::sort(records.begin(), records.end(), [](const TraceRecord& left, const TraceRecord& right) {
    if (left.wall_end_ms != right.wall_end_ms) return left.wall_end_ms < right.wall_end_ms;
    return left.seq < right.seq;
  });
  return records;
}

double round_digits(double value, int digits) {
  const double factor = std::pow(10.0, digits);
  return std::round(value * factor) / factor;
}

double percentile_value(const std::vector<double>& sorted, double ratio) {
  if (sorted.empty()) return 0.0;
  double index = std::ceil(static_cast<double>(sorted.size()) * ratio) - 1.0;
  if (index < 0.0) index = 0.0;
  const double maximum = static_cast<double>(sorted.size() - 1);
  if (index > maximum) index = maximum;
  return sorted[static_cast<std::size_t>(index)];
}

bool matches_verb(const std::string& name, const std::vector<std::string>& verbs) {
  for (const std::string& verb : verbs) {
    if (name.rfind(verb + "_", 0) == 0) return true;
    const std::string marker = "_" + verb + "_";
    if (name.find(marker) != std::string::npos) return true;
  }
  return false;
}

bool is_write_tool(const std::string& name) {
  return matches_verb(name, {"set", "write", "create", "add", "save", "delete", "remove", "move", "rename",
                             "attach", "connect", "apply", "load", "run", "execute", "start", "stop", "clear",
                             "erase", "import", "export"});
}

bool is_read_tool(const std::string& name) {
  return matches_verb(name, {"get", "list", "read", "search", "find", "describe", "inspect", "status", "tree",
                             "query", "show", "count"});
}

JsonValue top_entries(const std::map<std::string, double>& counts) {
  std::vector<std::pair<std::string, double>> entries(counts.begin(), counts.end());
  std::sort(entries.begin(), entries.end(),
            [](const std::pair<std::string, double>& left, const std::pair<std::string, double>& right) {
              if (left.second != right.second) return left.second > right.second;
              return left.first < right.first;
            });
  JsonValue array = JsonValue::array();
  const std::size_t limit = entries.size() < 10 ? entries.size() : 10;
  for (std::size_t index = 0; index < limit; ++index) {
    JsonValue entry = JsonValue::object();
    entry.set("name", JsonValue::string(entries[index].first));
    entry.set("count", JsonValue::number(entries[index].second));
    array.push(std::move(entry));
  }
  return array;
}

JsonValue local_trace_summary(const CommandContext& context, const spec::OptionsView& options) {
  const std::vector<TraceRecord> records = read_trace_records(context);
  std::vector<const TraceRecord*> calls;
  std::vector<double> durations;
  std::vector<const TraceRecord*> failures;
  std::map<std::string, double> tool_counts;
  std::map<std::string, double> error_counts;
  for (const TraceRecord& record : records) {
    if (record.kind != "tool_call") continue;
    calls.push_back(&record);
    if (record.duration_ms >= 0.0) durations.push_back(record.duration_ms);
    if (record.has_ok && !record.ok) failures.push_back(&record);
    const std::string tool = record.tool.empty() ? record.name : record.tool;
    if (!tool.empty()) tool_counts[tool] += 1.0;
  }
  std::sort(durations.begin(), durations.end());
  for (const TraceRecord* record : failures) {
    const std::string code = record->error_code.empty() ? "unknown" : record->error_code;
    error_counts[code] += 1.0;
  }
  double retries = 0.0;
  for (const TraceRecord* record : calls) {
    if (!record->retry_of.empty()) retries += 1.0;
  }
  std::vector<const TraceRecord*> ordered = calls;
  std::sort(ordered.begin(), ordered.end(), [](const TraceRecord* left, const TraceRecord* right) {
    return left->wall_end_ms < right->wall_end_ms;
  });
  int write_calls = 0;
  int read_after_write = 0;
  for (std::size_t index = 0; index < ordered.size(); ++index) {
    if (!is_write_tool(ordered[index]->tool)) continue;
    ++write_calls;
    if (index + 1 < ordered.size() && is_read_tool(ordered[index + 1]->tool)) ++read_after_write;
  }
  JsonValue summary = JsonValue::object();
  summary.set("schema_version", JsonValue::number(kTraceSchemaVersion));
  summary.set("calls", JsonValue::number(static_cast<double>(calls.size())));
  summary.set("succeeded", JsonValue::number(static_cast<double>(calls.size() - failures.size())));
  summary.set("failed", JsonValue::number(static_cast<double>(failures.size())));
  if (calls.empty()) {
    summary.set("success_rate", JsonValue::null_value());
  } else {
    summary.set("success_rate",
                JsonValue::number(round_digits(static_cast<double>(calls.size() - failures.size()) /
                                                   static_cast<double>(calls.size()),
                                               4)));
  }
  JsonValue latency = JsonValue::object();
  if (durations.empty()) {
    latency.set("p50", JsonValue::null_value());
    latency.set("p95", JsonValue::null_value());
    latency.set("p99", JsonValue::null_value());
    latency.set("max", JsonValue::null_value());
  } else {
    latency.set("p50", JsonValue::number(percentile_value(durations, 0.5)));
    latency.set("p95", JsonValue::number(percentile_value(durations, 0.95)));
    latency.set("p99", JsonValue::number(percentile_value(durations, 0.99)));
    latency.set("max", JsonValue::number(durations.back()));
  }
  summary.set("latency_ms", std::move(latency));
  JsonValue split = JsonValue::object();
  if (calls.empty()) {
    split.set("queue_wait", JsonValue::null_value());
    split.set("dispatch_wait", JsonValue::null_value());
    split.set("exec", JsonValue::null_value());
    split.set("serialize", JsonValue::null_value());
  } else {
    double queue = 0.0;
    double dispatch = 0.0;
    double exec = 0.0;
    double serialize = 0.0;
    for (const TraceRecord* record : calls) {
      queue += record->queue_wait_ms;
      dispatch += record->dispatch_wait_ms;
      exec += record->exec_ms;
      serialize += record->serialize_ms;
    }
    const double count = static_cast<double>(calls.size());
    split.set("queue_wait", JsonValue::number(round_digits(queue / count, 2)));
    split.set("dispatch_wait", JsonValue::number(round_digits(dispatch / count, 2)));
    split.set("exec", JsonValue::number(round_digits(exec / count, 2)));
    split.set("serialize", JsonValue::number(round_digits(serialize / count, 2)));
  }
  summary.set("latency_split_ms", std::move(split));
  summary.set("top_tools", top_entries(tool_counts));
  summary.set("top_errors", top_entries(error_counts));
  summary.set("retries", JsonValue::number(retries));
  if (write_calls == 0) {
    summary.set("read_after_write_ratio", JsonValue::null_value());
  } else {
    summary.set("read_after_write_ratio",
                JsonValue::number(round_digits(static_cast<double>(read_after_write) /
                                                   static_cast<double>(write_calls),
                                               4)));
  }
  if (options.has("--local-trace") && options.boolean("--local-trace")) {
    summary.set("source", JsonValue::string("cli-trace"));
  }
  return summary;
}

std::vector<services::gcp::RequestParam> encode_params(const JsonValue& args) {
  std::vector<services::gcp::RequestParam> params;
  if (!args.is_object()) return params;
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
    params.push_back(std::move(param));
  }
  return params;
}

NativeCall call_method(const Runner& runner, const std::string& method,
                       const std::vector<services::gcp::RequestParam>& params) {
  if (runner.factory == nullptr) {
    return native_call(*runner.endpoint, method, params, runner.instance_id, runner.timeout_millis);
  }
  return native_call(*runner.endpoint, method, params, runner.instance_id, runner.timeout_millis, *runner.factory);
}

NativeCall call_tool_method(const Runner& runner, const std::string& tool,
                           const std::vector<services::gcp::RequestParam>& params) {
  if (runner.factory == nullptr) {
    return native_tool_call(*runner.endpoint, tool, params, runner.instance_id, runner.timeout_millis);
  }
  return native_tool_call(*runner.endpoint, tool, params, runner.instance_id, runner.timeout_millis,
                          *runner.factory);
}

Step invoke(Runner& runner, const std::string& name, const std::string& tool, const JsonValue& args) {
  std::vector<services::gcp::RequestParam> params = encode_params(args);
  if (runner.confirm) params.push_back({"confirm", "true", ""});
  const NativeCall call = call_tool_method(runner, tool, params);
  if (!call.ok && !call.request_sent && !runner.failed) {
    runner.failed = true;
    runner.failure_exit_code = call.exit_code;
    runner.failure_message = call.message;
    runner.failure_suggestion = call.suggestion;
  }
  Step step;
  step.name = name;
  step.tool = tool;
  step.ok = call.ok;
  step.status = call.ok ? std::string("ok") : std::string("error");
  step.result = call.result;
  const JsonValue record = native_payload(step.result);
  step.request_id = text_field(record, "request_id");
  step.task_id = text_field(record, "task_id");
  const JsonValue* new_errors = record.find("new_errors_since_last_call");
  if (new_errors != nullptr && new_errors->is_number()) step.new_errors_since_last_call = new_errors->as_number();
  return step;
}

JsonValue step_value(const Step& step) {
  JsonValue value = JsonValue::object();
  value.set("name", JsonValue::string(step.name));
  value.set("tool", JsonValue::string(step.tool));
  value.set("ok", JsonValue::boolean(step.ok));
  value.set("status", JsonValue::string(step.status));
  value.set("result", step.result);
  value.set("request_id", JsonValue::string(step.request_id));
  value.set("task_id", JsonValue::string(step.task_id));
  value.set("new_errors_since_last_call", JsonValue::number(step.new_errors_since_last_call));
  return value;
}

JsonValue steps_value(const std::vector<Step>& steps) {
  JsonValue array = JsonValue::array();
  for (const Step& step : steps) array.push(step_value(step));
  return array;
}

bool steps_ok(const std::vector<Step>& steps) {
  for (const Step& step : steps) {
    if (!step.ok) return false;
  }
  return true;
}

double new_errors_total(const std::vector<Step>& steps) {
  double total = 0.0;
  for (const Step& step : steps) total += step.new_errors_since_last_call;
  return total;
}

void progress_line(const spec::OptionsView& options, const Step& step) {
  const bool enabled = options.boolean("--progress") || options.option_boolean("progress") ||
                       options.boolean("--detach");
  if (!enabled) return;
  JsonValue line = JsonValue::object();
  line.set("kind", JsonValue::string("progress"));
  line.set("command", JsonValue::string("debug.repro"));
  line.set("step", JsonValue::string(step.name));
  line.set("tool", JsonValue::string(step.tool));
  line.set("status", JsonValue::string(step.status));
  std::string text = line.dump_compact();
  text.push_back('\n');
  gda::cli::platform::write_stderr(text);
}

bool limit_of(const spec::OptionsView& options, int fallback, int& out, std::string& error) {
  std::string text;
  if (options.option_text("limitText", text) && !text.empty()) {
    char* end = nullptr;
    const long parsed = std::strtol(text.c_str(), &end, 10);
    if (end == nullptr || *end != '\0' || parsed < 0) {
      error = "--limit must be a non-negative integer";
      return false;
    }
    out = static_cast<int>(parsed);
    return true;
  }
  double number = 0.0;
  if (options.number("--limit", number) && number > 0.0) {
    if (number != std::floor(number)) {
      error = "--limit must be a non-negative integer";
      return false;
    }
    out = static_cast<int>(number);
    return true;
  }
  out = fallback;
  return true;
}

bool load_args(const spec::OptionsView& options, JsonValue& out, std::string& error) {
  out = JsonValue::object();
  std::string args_json;
  std::string args_file;
  const bool has_json = options.option_text("argsJson", args_json);
  const bool has_file = options.option_text("argsFile", args_file);
  if (has_json && has_file) {
    error = "use only one of --args and --args-file.";
    return false;
  }
  if (!has_json && !has_file) return true;
  std::string text;
  if (has_json) {
    text = args_json;
  } else if (args_file == "-") {
    std::string read_error;
    if (!gda::cli::platform::read_stdin_all(text, read_error)) {
      error = "cannot read --args-file - from stdin.";
      return false;
    }
  } else {
    std::string read_error;
    if (!gda::cli::platform::fs_read_file(args_file, text, read_error)) {
      error = "cannot read --args-file: " + args_file;
      return false;
    }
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

std::string confirmation_text(const std::string& command, const std::string& tool, const std::string& target,
                              const std::string& risk, const JsonValue& args) {
  return "confirm " + command + ": tool=" + tool + " target=" + target + " risk=" + risk +
         " args=" + args.dump_compact();
}

int confirm_or_refuse(const CommandContext& context, const std::string& command, const std::string& tool,
                      const std::string& target, const JsonValue& args, bool confirmed) {
  error_line(confirmation_text(command, tool, target, "high", args));
  if (confirmed) return 0;
  JsonValue details = JsonValue::object();
  details.set("command", JsonValue::string(command));
  details.set("tool", JsonValue::string(tool));
  details.set("target", JsonValue::string(target));
  details.set("risk", JsonValue::string("high"));
  details.set("args", args);
  const JsonValue envelope = model::failure_envelope(
      command, model::ExitCode::kConfirmationRequired,
      "gda " + command + " requires --confirm; no tool call was sent.", false,
      "review the tool, target, risk and arguments above, then re-run with --confirm.", &details,
      model::EnvelopeMeta());
  std::string text = model::render_json(envelope, context.pretty);
  text.push_back('\n');
  gda::cli::platform::write_stdout(text);
  return 4;
}

NativeCall trace_call(const Runner& runner, const std::string& traceparent) {
  std::vector<services::gcp::RequestParam> params;
  if (!traceparent.empty()) params.push_back({"traceparent", traceparent});
  return call_method(runner, "trace.get", params);
}

int emit(const CommandContext& context, const std::string& command, JsonValue data, bool ok,
         const Runner& runner) {
  if (runner.failed) {
    return report_failure(context, command, runner.failure_message, runner.failure_suggestion,
                          runner.failure_exit_code, false, true);
  }
  model::EnvelopeMeta meta;
  const JsonValue* instance = data.find("instance_id");
  if (instance != nullptr && instance->is_string()) meta.instance_id = instance->as_string();
  const JsonValue* trace = data.find("trace_id");
  meta.extra.push_back(
      {"trace_id", JsonValue::string(trace != nullptr && trace->is_string() ? trace->as_string() : std::string())});
  write_payload_meta(context, std::move(data), command, ok, meta);
  return ok ? 0 : 1;
}

int run_status(const CommandContext& context, const spec::OptionsView& options, Runner& runner) {
  std::vector<Step> steps;
  steps.push_back(invoke(runner, "editor", "system_status", JsonValue::object()));
  JsonValue game_args = JsonValue::object();
  game_args.set("action", JsonValue::string("status"));
  steps.push_back(invoke(runner, "game", "get_game_state", game_args));
  JsonValue trace_context = JsonValue::null_value();
  Runner trace_runner = runner;
  const NativeCall trace = trace_call(trace_runner, std::string());
  if (trace.ok && trace.result.is_object()) trace_context = trace.result;
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(runner.instance_id));
  data.set("trace_id", JsonValue::string(text_field(trace_context, "trace_id")));
  data.set("steps", steps_value(steps));
  data.set("trace", trace_context);
  data.set("local_trace", local_trace_summary(context, options));
  return emit(context, "debug.status", std::move(data), steps_ok(steps), runner);
}

int run_errors(const CommandContext& context, const spec::OptionsView& options, Runner& runner) {
  int limit = kDefaultLimit;
  std::string error;
  if (!limit_of(options, kDefaultLimit, limit, error)) {
    return report_failure(context, "debug.errors", error, std::string(), 3, false, true);
  }
  std::vector<Step> steps;
  JsonValue errors_args = JsonValue::object();
  errors_args.set("action", JsonValue::string("errors"));
  errors_args.set("limit", JsonValue::number(static_cast<double>(limit)));
  steps.push_back(invoke(runner, "debugger_errors", "get_debugger_stream", errors_args));
  JsonValue log_args = JsonValue::object();
  log_args.set("limit", JsonValue::number(static_cast<double>(limit)));
  steps.push_back(invoke(runner, "game_log", "get_game_log_entries", log_args));
  const JsonValue entries = entries_of(steps[0].result);
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(runner.instance_id));
  data.set("steps", steps_value(steps));
  data.set("entries", entries);
  data.set("error_count", JsonValue::number(static_cast<double>(entries.size())));
  data.set("watermark", JsonValue::number(new_errors_total(steps)));
  return emit(context, "debug.errors", std::move(data), steps_ok(steps), runner);
}

int run_output(const CommandContext& context, const spec::OptionsView& options, Runner& runner) {
  int limit = kDefaultLimit;
  std::string error;
  if (!limit_of(options, kDefaultLimit, limit, error)) {
    return report_failure(context, "debug.output", error, std::string(), 3, false, true);
  }
  JsonValue stream_args = JsonValue::object();
  stream_args.set("action", JsonValue::string("output"));
  stream_args.set("limit", JsonValue::number(static_cast<double>(limit)));
  const Step step = invoke(runner, "debugger_output", "get_debugger_stream", stream_args);
  std::vector<Step> steps;
  steps.push_back(step);
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(runner.instance_id));
  data.set("steps", steps_value(steps));
  data.set("lines", entries_of(step.result));
  return emit(context, "debug.output", std::move(data), step.ok, runner);
}

int run_stack(const CommandContext& context, Runner& runner) {
  std::vector<Step> steps;
  steps.push_back(invoke(runner, "stack", "get_debug_stack", JsonValue::object()));
  steps.push_back(invoke(runner, "scene_tree", "get_debugger_scene_tree", JsonValue::object()));
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(runner.instance_id));
  data.set("steps", steps_value(steps));
  return emit(context, "debug.stack", std::move(data), steps_ok(steps), runner);
}

int run_inspect(const CommandContext& context, const spec::OptionsView& options, Runner& runner) {
  std::string action;
  if (!options.text("--action", action) || action.empty()) action = "object";
  std::string path;
  const bool has_path = options.text("--path", path) && !path.empty();
  std::vector<Step> steps;
  JsonValue info_args = JsonValue::object();
  info_args.set("action", JsonValue::string(action));
  if (has_path) info_args.set("path", JsonValue::string(path));
  steps.push_back(invoke(runner, "debug_info", "get_debug_info", info_args));
  if (has_path) {
    JsonValue object_args = JsonValue::object();
    object_args.set("path", JsonValue::string(path));
    steps.push_back(invoke(runner, "object_info", "get_debug_object_info", object_args));
  }
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(runner.instance_id));
  data.set("action", JsonValue::string(action));
  data.set("path", JsonValue::string(has_path ? path : std::string()));
  data.set("steps", steps_value(steps));
  return emit(context, "debug.inspect", std::move(data), steps_ok(steps), runner);
}

int run_trace(const CommandContext& context, const spec::OptionsView& options, Runner& runner) {
  std::string traceparent;
  options.text("--traceparent", traceparent);
  const NativeCall call = trace_call(runner, traceparent);
  if (!call.ok) {
    return report_failure(context, "debug.trace", call.message, call.suggestion, call.exit_code, call.request_sent,
                          true);
  }
  const JsonValue record = as_record(call.result);
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(runner.instance_id));
  data.set("trace_id", JsonValue::string(text_field(record, "trace_id")));
  data.set("traceparent", JsonValue::string(text_field(record, "traceparent")));
  data.set("span_id", JsonValue::string(text_field(record, "span_id")));
  data.set("parent_span", JsonValue::string(text_field(record, "parent_span")));
  data.set("local_trace", local_trace_summary(context, options));
  return emit(context, "debug.trace", std::move(data), true, runner);
}

int run_report(const CommandContext& context, const spec::OptionsView& options, Runner& runner) {
  std::vector<Step> steps;
  JsonValue errors_args = JsonValue::object();
  errors_args.set("action", JsonValue::string("errors"));
  errors_args.set("limit", JsonValue::number(static_cast<double>(kReportLimit)));
  steps.push_back(invoke(runner, "errors", "get_debugger_stream", errors_args));
  JsonValue log_args = JsonValue::object();
  log_args.set("limit", JsonValue::number(static_cast<double>(kReportLimit)));
  steps.push_back(invoke(runner, "game_log", "get_game_log_entries", log_args));
  JsonValue monitor_args = JsonValue::object();
  monitor_args.set("action", JsonValue::string("status"));
  steps.push_back(invoke(runner, "monitor", "game_monitor", monitor_args));
  JsonValue trace_context = JsonValue::null_value();
  Runner trace_runner = runner;
  const NativeCall trace = trace_call(trace_runner, std::string());
  if (trace.ok && trace.result.is_object()) trace_context = trace.result;
  std::string label;
  options.text("--label", label);
  std::string image;
  options.text("--image", image);
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(runner.instance_id));
  data.set("label", JsonValue::string(label));
  data.set("trace_id", JsonValue::string(text_field(trace_context, "trace_id")));
  data.set("steps", steps_value(steps));
  data.set("errors", entries_of(steps[0].result));
  data.set("log_entries", entries_of(steps[1].result));
  data.set("local_trace", local_trace_summary(context, options));
  data.set("image_path", JsonValue::string(png_path(image)));
  std::string file;
  if (options.option_text("file", file) && !file.empty()) {
    std::string write_error;
    const std::string text = data.dump_pretty() + "\n";
    if (!gda::cli::platform::fs_write_file(file, text, write_error)) {
      return report_failure(context, "debug.report", "cannot write the report file: " + file,
                            "Pass --report-file with a writable path.", 1, true, false);
    }
  }
  return emit(context, "debug.report", std::move(data), steps_ok(steps), runner);
}

int run_repro(const CommandContext& context, const spec::OptionsView& options, Runner& runner) {
  JsonValue args;
  std::string error;
  if (!load_args(options, args, error)) {
    return report_failure(context, "debug.repro", error, std::string(), 3, false, true);
  }
  std::string path;
  const bool has_path = options.text("--path", path) && !path.empty();
  std::string capture_target;
  if (!options.text("--target", capture_target) || capture_target.empty()) capture_target = "game";
  const std::string target_label =
      runner.instance_id.empty() ? std::string("native-ipc") : "instance:" + runner.instance_id;
  JsonValue summary_args = args;
  summary_args.set("path", JsonValue::string(has_path ? path : std::string()));
  summary_args.set("target", JsonValue::string(capture_target));
  const bool confirmed = options.boolean("--confirm") || options.option_boolean("confirm");
  const int confirmation =
      confirm_or_refuse(context, "debug.repro", "editor_scene_control + game_input + capture", target_label,
                        summary_args, confirmed);
  if (confirmation != 0) return confirmation;
  Runner step_runner = runner;
  step_runner.confirm = confirmed;
  double timeout_seconds = 0.0;
  if (options.number("--timeout", timeout_seconds) && timeout_seconds > 0.0) {
    step_runner.timeout_millis = static_cast<int>(timeout_seconds * 1000.0);
  }
  std::vector<Step> steps;
  JsonValue play_args = JsonValue::object();
  play_args.set("action", JsonValue::string("play"));
  if (has_path) play_args.set("path", JsonValue::string(path));
  steps.push_back(invoke(step_runner, "play", "editor_scene_control", play_args));
  progress_line(options, steps.back());
  JsonValue input_args = args;
  input_args.set("action", JsonValue::string("sequence"));
  steps.push_back(invoke(step_runner, "input", "game_input", input_args));
  progress_line(options, steps.back());
  JsonValue sample_args = args;
  sample_args.set("action", JsonValue::string("sample"));
  steps.push_back(invoke(step_runner, "sample", "get_game_evidence", sample_args));
  progress_line(options, steps.back());
  JsonValue capture_args = JsonValue::object();
  capture_args.set("target", JsonValue::string(capture_target));
  capture_args.set("save", JsonValue::boolean(true));
  double after_frames = 0.0;
  if (options.number("--after-frames", after_frames)) {
    capture_args.set("after_frames", JsonValue::number(after_frames));
  }
  std::string when;
  if (options.text("--when", when) && !when.empty()) capture_args.set("when", JsonValue::string(when));
  steps.push_back(invoke(step_runner, "capture", "capture_editor_viewport", capture_args));
  progress_line(options, steps.back());
  JsonValue stream_args = JsonValue::object();
  stream_args.set("action", JsonValue::string("errors"));
  stream_args.set("limit", JsonValue::number(static_cast<double>(kDefaultLimit)));
  steps.push_back(invoke(step_runner, "errors", "get_debugger_stream", stream_args));
  progress_line(options, steps.back());
  std::string image_path;
  for (const Step& step : steps) {
    if (step.name != "capture") continue;
    image_path = text_field(step.result, "path");
    if (image_path.empty()) image_path = text_field(step.result, "image_path");
    break;
  }
  std::string task_id;
  for (const Step& step : steps) {
    if (step.task_id.empty()) continue;
    task_id = step.task_id;
    break;
  }
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(runner.instance_id));
  data.set("steps", steps_value(steps));
  data.set("image_path", JsonValue::string(png_path(image_path)));
  data.set("task_id", JsonValue::string(task_id));
  data.set("detached", JsonValue::boolean(options.boolean("--detach")));
  data.set("new_errors_since_last_call", JsonValue::number(new_errors_total(steps)));
  return emit(context, "debug.repro", std::move(data), steps_ok(steps), step_runner);
}

bool is_sequence_subcommand(const std::string& sub) {
  return sub == "status" || sub == "errors" || sub == "output" || sub == "stack" || sub == "inspect" ||
         sub == "trace" || sub == "report" || sub == "repro";
}

}  // namespace

int debug_sequence(const CommandContext& context, const std::string& sub,
                   const std::vector<std::string>& positional, const ChannelFactory& factory) {
  const std::string path = "debug." + sub;
  if (!is_sequence_subcommand(sub)) {
    const spec::CommandSpec* command = spec::find_command(path);
    if (command == nullptr) {
      return report_failure(context, path,
                            "unknown debug subcommand: use status, errors, output, stack, inspect, trace, repro, or "
                            "report",
                            std::string(), 3, false, true);
    }
    return domain_command(context, *command, sub, positional, factory);
  }
  const spec::OptionsView& options = *context.options;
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
  Runner runner;
  runner.endpoint = &resolution.target.endpoint;
  runner.instance_id = native_identity(resolution.target);
  runner.timeout_millis = request_timeout_millis(options);
  runner.factory = &factory;
  if (sub == "status") return run_status(context, options, runner);
  if (sub == "errors") return run_errors(context, options, runner);
  if (sub == "output") return run_output(context, options, runner);
  if (sub == "stack") return run_stack(context, runner);
  if (sub == "inspect") return run_inspect(context, options, runner);
  if (sub == "trace") return run_trace(context, options, runner);
  if (sub == "report") return run_report(context, options, runner);
  return run_repro(context, options, runner);
}

}  // namespace app
}  // namespace cli
}  // namespace gda
