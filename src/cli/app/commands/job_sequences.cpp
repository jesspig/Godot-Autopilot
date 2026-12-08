#include "app/commands/job_sequences.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/commands/helpers.hpp"
#include "app/native.hpp"
#include "app/output.hpp"
#include "model/envelope.hpp"
#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/gcp/request.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

constexpr char kJobUsage[] = "job requires list, status, wait, cancel, or logs";
constexpr char kUnknownJob[] = "unknown job subcommand: use list, status, wait, cancel, or logs";
constexpr char kNoEndpoint[] =
    "no native IPC endpoint is available for this instance; pass --socket or --id from 'gda editor list'.";
constexpr char kDefaultCancelReason[] = "cancelled by gda job cancel";
constexpr char kCancelTool[] = "task.cancel";
constexpr char kInterruptedState[] = "interrupted";
constexpr int kGcpCursorExpired = 10;
constexpr int kGcpTaskNotFound = 14;
constexpr int kPollIntervalMillis = 250;
constexpr double kDefaultWaitSeconds = 300.0;
constexpr double kDefaultRetries = 2.0;
constexpr double kDefaultCursor = 0.0;
constexpr double kDefaultLimit = 50.0;
constexpr double kMaxGeneration = 2147483647.0;

struct Binding {
  target::ResolvedTarget target;
  std::string instance_id;
  int generation = 0;
};

struct TaskSnapshot {
  std::string task_id;
  std::string instance_id;
  int generation = 0;
  std::string state;
  std::string cancel_stage;
  double progress = 0.0;
  std::string progress_message;
  JsonValue result;
  std::string error_symbol;
  std::string error_message;
};

struct EventSnapshot {
  double seq = 0.0;
  std::string instance_id;
  std::string event_type;
  JsonValue payload;
  std::string traceparent;
  std::string task_id;
  std::string request_id;
};

struct JobRecord {
  std::string task_id;
  std::string instance_id;
  int generation = 0;
  std::string state;
  std::string cancel_stage;
  double progress = 0.0;
  std::string progress_message;
  JsonValue result;
  std::string error_symbol;
  std::string error_message;
  std::string command;
  std::string started_at;
  std::string updated_at;
  bool terminal = false;
  bool has_cursor = false;
  double cursor = 0.0;
};

struct StoreEntry {
  std::string key;
  JobRecord record;
};

struct TaskReply {
  bool ok = false;
  int exit_code = 2;
  int gcp_code = 0;
  bool request_sent = false;
  std::string message;
  std::string suggestion;
  JsonValue result;
};

std::string text_member(const JsonValue& value, std::string_view key) {
  if (!value.is_object()) return std::string();
  const JsonValue* field = value.find(key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

double number_member(const JsonValue& value, std::string_view key) {
  if (!value.is_object()) return 0.0;
  const JsonValue* field = value.find(key);
  if (field == nullptr || !field->is_number()) return 0.0;
  return field->as_number();
}

bool is_terminal_state(const std::string& state) {
  return state == "succeeded" || state == "failed" || state == "cancelled" || state == "interrupted" ||
         state == "expired" || state == "not_found";
}

bool is_cancel_stage(const std::string& stage) {
  return stage == "requested" || stage == "acknowledged" || stage == "draining" || stage == "completed";
}

bool non_negative_integer(double value) {
  return std::isfinite(value) && value >= 0.0 && std::floor(value) == value;
}

std::string integer_text(double value) { return std::to_string(static_cast<long long>(value)); }

std::string now_iso() {
  return gda::cli::platform::clock_format_iso_millis(gda::cli::platform::clock_now_millis());
}

std::string key_of(const std::string& instance_id, int generation, const std::string& task_id) {
  return instance_id + ":" + std::to_string(generation) + ":" + task_id;
}

std::string jobs_store_path(const CommandContext& context) {
  return gda::cli::platform::path_join(context.cli_home, "jobs.json");
}

JsonValue record_json(const JobRecord& record) {
  JsonValue value = JsonValue::object();
  value.set("task_id", JsonValue::string(record.task_id));
  value.set("instance_id", JsonValue::string(record.instance_id));
  value.set("generation", JsonValue::number(record.generation));
  value.set("state", JsonValue::string(record.state));
  value.set("cancel_stage", JsonValue::string(record.cancel_stage));
  value.set("progress", JsonValue::number(record.progress));
  value.set("progress_message", JsonValue::string(record.progress_message));
  value.set("result", record.result);
  value.set("error_symbol", JsonValue::string(record.error_symbol));
  value.set("error_message", JsonValue::string(record.error_message));
  value.set("command", JsonValue::string(record.command));
  value.set("started_at", JsonValue::string(record.started_at));
  value.set("updated_at", JsonValue::string(record.updated_at));
  value.set("terminal", JsonValue::boolean(record.terminal));
  if (record.has_cursor) value.set("cursor", JsonValue::number(record.cursor));
  return value;
}

JobRecord record_from_json(const JsonValue& value, bool& valid) {
  JobRecord record;
  record.task_id = text_member(value, "task_id");
  record.instance_id = text_member(value, "instance_id");
  record.generation = static_cast<int>(number_member(value, "generation"));
  record.state = text_member(value, "state");
  record.cancel_stage = text_member(value, "cancel_stage");
  record.progress = number_member(value, "progress");
  record.progress_message = text_member(value, "progress_message");
  const JsonValue* result = value.find("result");
  if (result != nullptr) record.result = *result;
  record.error_symbol = text_member(value, "error_symbol");
  record.error_message = text_member(value, "error_message");
  record.command = text_member(value, "command");
  record.started_at = text_member(value, "started_at");
  record.updated_at = text_member(value, "updated_at");
  const JsonValue* terminal = value.find("terminal");
  record.terminal = terminal != nullptr && terminal->is_boolean() && terminal->as_boolean();
  const JsonValue* cursor = value.find("cursor");
  record.has_cursor = cursor != nullptr && cursor->is_number();
  if (record.has_cursor) record.cursor = cursor->as_number();
  valid = !record.task_id.empty();
  return record;
}

void read_store(const CommandContext& context, std::vector<StoreEntry>& out) {
  out.clear();
  std::string text;
  std::string error;
  if (!gda::cli::platform::fs_read_file(jobs_store_path(context), text, error)) return;
  JsonValue parsed;
  std::string parse_error;
  if (!gda::cli::model::parse_json(text, parsed, parse_error)) return;
  if (!parsed.is_object()) return;
  for (const JsonValue::Member& member : parsed.members()) {
    if (!member.second.is_object()) continue;
    bool valid = false;
    JobRecord record = record_from_json(member.second, valid);
    if (!valid) continue;
    StoreEntry entry;
    entry.key = member.first;
    entry.record = std::move(record);
    out.push_back(std::move(entry));
  }
}

void write_store(const CommandContext& context, const std::vector<StoreEntry>& entries) {
  const std::string file = jobs_store_path(context);
  JsonValue document = JsonValue::object();
  for (const StoreEntry& entry : entries) document.set(entry.key, record_json(entry.record));
  std::string text = document.dump_pretty();
  text.push_back('\n');
  std::string error;
  const std::string parent = gda::cli::platform::path_parent(file);
  if (!parent.empty()) gda::cli::platform::fs_make_directories(parent, error);
  const std::string temp = file + "." + std::to_string(gda::cli::platform::process_current_pid()) + ".tmp";
  if (!gda::cli::platform::fs_write_file(temp, text, error)) return;
  gda::cli::platform::fs_replace_file(temp, file, error);
}

const JobRecord* store_find(const std::vector<StoreEntry>& entries, const std::string& key) {
  for (const StoreEntry& entry : entries) {
    if (entry.key == key) return &entry.record;
  }
  return nullptr;
}

void store_put(std::vector<StoreEntry>& entries, const std::string& key, const JobRecord& record) {
  for (StoreEntry& entry : entries) {
    if (entry.key != key) continue;
    entry.record = record;
    return;
  }
  StoreEntry entry;
  entry.key = key;
  entry.record = record;
  entries.push_back(std::move(entry));
}

const JobRecord* persisted_for(const std::vector<StoreEntry>& entries, const std::string& task_id,
                               const std::string& instance_id, int generation) {
  const JobRecord* exact = store_find(entries, key_of(instance_id, generation, task_id));
  if (exact != nullptr) return exact;
  const JobRecord* first = nullptr;
  for (const StoreEntry& entry : entries) {
    if (entry.record.task_id != task_id) continue;
    if (entry.record.instance_id != instance_id || entry.record.generation != generation) return &entry.record;
    if (first == nullptr) first = &entry.record;
  }
  return first;
}

bool record_mismatch(const JobRecord& record, const Binding& binding) {
  return record.instance_id != binding.instance_id || record.generation != binding.generation;
}

TaskSnapshot parse_task(const JsonValue& value) {
  TaskSnapshot task;
  if (!value.is_object()) return task;
  task.task_id = text_member(value, "task_id");
  task.instance_id = text_member(value, "instance_id");
  task.generation = static_cast<int>(number_member(value, "generation"));
  task.state = text_member(value, "state");
  task.cancel_stage = text_member(value, "cancel_stage");
  task.progress = number_member(value, "progress");
  task.progress_message = text_member(value, "progress_message");
  const JsonValue* result = value.find("result");
  if (result != nullptr) task.result = *result;
  task.error_symbol = text_member(value, "error_symbol");
  task.error_message = text_member(value, "error_message");
  return task;
}

EventSnapshot parse_event(const JsonValue& value) {
  EventSnapshot event;
  if (!value.is_object()) return event;
  event.seq = number_member(value, "seq");
  event.instance_id = text_member(value, "instance_id");
  event.event_type = text_member(value, "event_type");
  const JsonValue* payload = value.find("payload");
  if (payload != nullptr) event.payload = *payload;
  event.traceparent = text_member(value, "traceparent");
  event.task_id = text_member(value, "task_id");
  event.request_id = text_member(value, "request_id");
  return event;
}

bool task_mismatch(const TaskSnapshot& task, const Binding& binding) {
  if (!task.task_id.empty() && !task.instance_id.empty() && task.instance_id != binding.instance_id) return true;
  return task.generation != 0 && task.generation != binding.generation;
}

JsonValue task_data(const TaskSnapshot& task) {
  JsonValue data = JsonValue::object();
  data.set("task_id", JsonValue::string(task.task_id));
  data.set("instance_id", JsonValue::string(task.instance_id));
  data.set("generation", JsonValue::number(task.generation));
  data.set("state", JsonValue::string(task.state));
  data.set("cancel_stage", JsonValue::string(task.cancel_stage));
  data.set("progress", JsonValue::number(task.progress));
  data.set("progress_message", JsonValue::string(task.progress_message));
  data.set("result", task.result);
  data.set("error_symbol", JsonValue::string(task.error_symbol));
  data.set("error_message", JsonValue::string(task.error_message));
  return data;
}

JsonValue task_data(const JobRecord& record) {
  JsonValue data = JsonValue::object();
  data.set("task_id", JsonValue::string(record.task_id));
  data.set("instance_id", JsonValue::string(record.instance_id));
  data.set("generation", JsonValue::number(record.generation));
  data.set("state", JsonValue::string(record.state));
  data.set("cancel_stage", JsonValue::string(record.cancel_stage));
  data.set("progress", JsonValue::number(record.progress));
  data.set("progress_message", JsonValue::string(record.progress_message));
  data.set("result", record.result);
  data.set("error_symbol", JsonValue::string(record.error_symbol));
  data.set("error_message", JsonValue::string(record.error_message));
  return data;
}

JsonValue event_data(const EventSnapshot& event) {
  JsonValue data = JsonValue::object();
  data.set("seq", JsonValue::number(event.seq));
  data.set("instance_id", JsonValue::string(event.instance_id));
  data.set("task_id", JsonValue::string(event.task_id));
  data.set("event_type", JsonValue::string(event.event_type));
  data.set("traceparent", JsonValue::string(event.traceparent));
  data.set("request_id", JsonValue::string(event.request_id));
  data.set("payload", event.payload);
  return data;
}

void merge_members(JsonValue& target, const JsonValue& source) {
  for (const JsonValue::Member& member : source.members()) target.set(member.first, member.second);
}

JobRecord persist(std::vector<StoreEntry>& entries, const std::string& command, const TaskSnapshot& task,
                  const Binding& binding) {
  const std::string key = key_of(binding.instance_id, binding.generation, task.task_id);
  JobRecord record;
  record.task_id = task.task_id;
  record.instance_id = task.instance_id.empty() ? binding.instance_id : task.instance_id;
  record.generation = task.generation == 0 ? binding.generation : task.generation;
  record.state = task.state;
  record.cancel_stage = task.cancel_stage;
  record.progress = task.progress;
  record.progress_message = task.progress_message;
  record.result = task.result;
  record.error_symbol = task.error_symbol;
  record.error_message = task.error_message;
  record.command = command;
  const JobRecord* previous = store_find(entries, key);
  const std::string now = now_iso();
  record.started_at = previous != nullptr && !previous->started_at.empty() ? previous->started_at : now;
  record.updated_at = now;
  record.terminal = is_terminal_state(task.state);
  store_put(entries, key, record);
  return record;
}

int gcp_code_from_message(const std::string& message) {
  const std::string marker = " failed (code ";
  const std::size_t position = message.find(marker);
  if (position == std::string::npos) return 0;
  const std::size_t begin = position + marker.size();
  std::size_t end = begin;
  while (end < message.size()) {
    const char ch = message[end];
    if ((ch >= '0' && ch <= '9') || (ch == '-' && end == begin)) {
      ++end;
      continue;
    }
    break;
  }
  if (end == begin) return 0;
  return static_cast<int>(std::strtol(message.substr(begin, end - begin).c_str(), nullptr, 10));
}

model::EnvelopeMeta meta_for(const JsonValue& data) {
  model::EnvelopeMeta meta;
  const JsonValue* instance = data.find("instance_id");
  if (instance != nullptr && instance->is_string()) meta.instance_id = instance->as_string();
  const JsonValue* task = data.find("task_id");
  const std::string task_id = task != nullptr && task->is_string() ? task->as_string() : std::string();
  meta.extra.push_back(std::make_pair(std::string("task_id"), JsonValue::string(task_id)));
  const JsonValue* generation = data.find("generation");
  const double value = generation != nullptr && generation->is_number() ? generation->as_number() : 0.0;
  meta.extra.push_back(std::make_pair(std::string("generation"), JsonValue::number(value)));
  return meta;
}

int emit_payload(const CommandContext& context, const std::string& command, JsonValue data, bool ok) {
  const model::EnvelopeMeta meta = meta_for(data);
  write_payload_meta(context, std::move(data), command, ok, meta);
  return ok ? 0 : 1;
}

int emit_failure(const CommandContext& context, const std::string& command, JsonValue data, const std::string& code,
                 const std::string& message, const JsonValue& details) {
  const model::EnvelopeMeta meta = meta_for(data);
  JsonValue error = JsonValue::object();
  error.set("code", JsonValue::string(code));
  error.set("message", JsonValue::string(message));
  error.set("retryable", JsonValue::boolean(false));
  error.set("request_sent", JsonValue::boolean(false));
  for (const JsonValue::Member& member : details.members()) error.set(member.first, member.second);
  JsonValue envelope = JsonValue::object();
  envelope.set("schema_version", JsonValue::number(1));
  envelope.set("ok", JsonValue::boolean(false));
  envelope.set("command", JsonValue::string(command));
  envelope.set("data", std::move(data));
  envelope.set("error", std::move(error));
  write_payload_meta(context, std::move(envelope), command, false, meta);
  error_line(message);
  return 1;
}

int interrupted_record(const CommandContext& context, const std::string& command, const std::string& task_id,
                       const JobRecord& previous, const Binding& binding) {
  JobRecord record = previous;
  record.state = kInterruptedState;
  record.updated_at = now_iso();
  record.terminal = true;
  std::vector<StoreEntry> entries;
  read_store(context, entries);
  store_put(entries, key_of(record.instance_id, record.generation, record.task_id), record);
  write_store(context, entries);
  JsonValue details = JsonValue::object();
  details.set("task_id", JsonValue::string(task_id));
  details.set("instance_id", JsonValue::string(binding.instance_id));
  details.set("generation", JsonValue::number(binding.generation));
  details.set("belonged_to_instance_id", JsonValue::string(record.instance_id));
  details.set("belonged_to_generation", JsonValue::number(record.generation));
  details.set("interrupted", JsonValue::boolean(true));
  JsonValue data = JsonValue::object();
  merge_members(data, details);
  const std::string message =
      "job " + task_id + " belongs to a different instance/generation (" + record.instance_id + "/" +
      std::to_string(record.generation) + "); the current target is " + binding.instance_id + "/" +
      std::to_string(binding.generation) +
      ". Re-run the command against the original instance, or list current jobs with 'gda job list'.";
  return emit_failure(context, command, std::move(data), kInterruptedState, message, details);
}

int interrupted_native(const CommandContext& context, const std::string& command, const std::string& task_id,
                       const Binding& binding) {
  JsonValue details = JsonValue::object();
  details.set("task_id", JsonValue::string(task_id));
  details.set("instance_id", JsonValue::string(binding.instance_id));
  details.set("generation", JsonValue::number(binding.generation));
  details.set("interrupted", JsonValue::boolean(true));
  JsonValue data = JsonValue::object();
  merge_members(data, details);
  const std::string message = "job " + task_id +
                              " came from a different instance/generation than the current target " +
                              binding.instance_id + "/" + std::to_string(binding.generation) +
                              ". Re-run against the original instance, or list current jobs with 'gda job list'.";
  return emit_failure(context, command, std::move(data), kInterruptedState, message, details);
}

int interrupted_wait(const CommandContext& context, const std::string& command, const std::string& task_id,
                     const Binding& binding) {
  std::vector<StoreEntry> entries;
  read_store(context, entries);
  const JobRecord* existing = persisted_for(entries, task_id, binding.instance_id, binding.generation);
  JobRecord record;
  if (existing != nullptr) {
    record = *existing;
  } else {
    record.task_id = task_id;
    record.instance_id = binding.instance_id;
    record.generation = binding.generation;
  }
  record.state = kInterruptedState;
  record.updated_at = now_iso();
  record.terminal = true;
  store_put(entries, key_of(record.instance_id, record.generation, record.task_id), record);
  write_store(context, entries);
  JsonValue details = JsonValue::object();
  details.set("task_id", JsonValue::string(task_id));
  details.set("instance_id", JsonValue::string(binding.instance_id));
  details.set("generation", JsonValue::number(binding.generation));
  details.set("state", JsonValue::string(kInterruptedState));
  details.set("interrupted", JsonValue::boolean(true));
  JsonValue data = JsonValue::object();
  merge_members(data, details);
  const std::string message = "job " + task_id +
                              " was interrupted before it finished; the terminal state is preserved in the local "
                              "job store. Re-run 'gda job status " +
                              task_id + "' against the original instance to inspect it.";
  return emit_failure(context, command, std::move(data), kInterruptedState, message, details);
}

int not_found(const CommandContext& context, const std::string& command, const std::string& task_id,
              const Binding& binding, bool with_state) {
  JsonValue details = JsonValue::object();
  details.set("task_id", JsonValue::string(task_id));
  details.set("instance_id", JsonValue::string(binding.instance_id));
  details.set("generation", JsonValue::number(binding.generation));
  if (with_state) details.set("state", JsonValue::string("not_found"));
  JsonValue data = JsonValue::object();
  merge_members(data, details);
  return emit_failure(context, command, std::move(data), "not_found",
                      "job " + task_id + " was not found or expired.", details);
}

int resync_required(const CommandContext& context, const std::string& command, const std::string& task_id,
                    const Binding& binding, double cursor, const std::string& message) {
  JsonValue details = JsonValue::object();
  details.set("task_id", JsonValue::string(task_id));
  details.set("instance_id", JsonValue::string(binding.instance_id));
  details.set("cursor", JsonValue::number(cursor));
  JsonValue data = JsonValue::object();
  merge_members(data, details);
  return emit_failure(context, command, std::move(data), "resync_required", message, details);
}

int confirmation_required(const CommandContext& context, const std::string& command, const std::string& tool,
                          const std::string& instance_id,
                          const std::vector<services::gcp::RequestParam>& params) {
  std::string args_json = "[";
  for (std::size_t index = 0; index < params.size(); ++index) {
    if (index > 0) args_json += ",";
    args_json += "{\"key\":\"" + params[index].key + "\",\"value\":" + params[index].value + "}";
  }
  args_json += "]";
  error_line("confirm " + command + ": tool=" + tool + " target=instance:" + instance_id + " risk=high args=" +
             args_json);
  JsonValue details = JsonValue::object();
  details.set("command", JsonValue::string(command));
  details.set("tool", JsonValue::string(tool));
  details.set("target", JsonValue::string("instance:" + instance_id));
  details.set("risk", JsonValue::string("high"));
  details.set("args", JsonValue::string(args_json));
  const model::JsonValue* details_ptr = &details;
  const model::JsonValue envelope = model::failure_envelope(
      command, model::ExitCode::kConfirmationRequired,
      "gda " + command + " requires --confirm; no tool call was sent.", false,
      "review the tool, target, risk and arguments above, then re-run with --confirm.", details_ptr,
      model::EnvelopeMeta());
  std::string text = model::render_json(envelope, context.pretty);
  text.push_back('\n');
  gda::cli::platform::write_stdout(text);
  return 4;
}

bool numeric_option(const spec::OptionsView& options, std::string_view name, double fallback, double& out) {
  std::string text;
  if (options.text(name, text) && !text.empty()) {
    char* end = nullptr;
    const double parsed = std::strtod(text.c_str(), &end);
    if (end == nullptr || *end != '\0' || !std::isfinite(parsed)) return false;
    out = parsed;
    return true;
  }
  if (options.number(name, out)) return true;
  out = fallback;
  return true;
}

bool wait_timeout_millis(const spec::OptionsView& options, double& out) {
  double seconds = kDefaultWaitSeconds;
  std::string text;
  if (options.option_text("timeoutText", text) && !text.empty()) {
    char* end = nullptr;
    const double parsed = std::strtod(text.c_str(), &end);
    if (end == nullptr || *end != '\0' || !std::isfinite(parsed) || parsed <= 0.0) return false;
    seconds = parsed;
  }
  out = seconds * 1000.0;
  return true;
}

TaskReply task_request(const CommandContext& context, const Binding& binding, const std::string& method,
                       const std::vector<services::gcp::RequestParam>& params, const ChannelFactory& factory) {
  const NativeCall call = native_call(binding.target.endpoint, method, params, binding.instance_id,
                                      request_timeout_millis(*context.options), factory);
  TaskReply reply;
  reply.ok = call.ok;
  reply.exit_code = call.exit_code;
  reply.gcp_code = gcp_code_from_message(call.message);
  reply.request_sent = call.request_sent;
  reply.message = call.message;
  reply.suggestion = call.suggestion;
  reply.result = call.result;
  return reply;
}

void progress_line(const CommandContext& context, const std::string& command, const std::string& state,
                   const std::string& task_id) {
  if (state != "reconnect" && !context.options->boolean("--progress") && !context.options->boolean("--detach")) {
    return;
  }
  JsonValue line = JsonValue::object();
  line.set("kind", JsonValue::string("progress"));
  line.set("command", JsonValue::string(command));
  line.set("state", JsonValue::string(state));
  line.set("task_id", JsonValue::string(task_id));
  std::string text = line.dump_compact();
  text.push_back('\n');
  gda::cli::platform::write_stderr(text);
}

std::string positional_id(const std::vector<std::string>& positional) {
  return positional.empty() ? std::string() : positional[0];
}

std::vector<services::gcp::RequestParam> task_params(const Binding& binding, const std::string& task_id) {
  std::vector<services::gcp::RequestParam> params;
  params.push_back({"task_id", task_id});
  params.push_back({"generation", std::to_string(binding.generation)});
  return params;
}

int run_list(const CommandContext& context, const Binding& binding, const std::string& sub,
             const ChannelFactory& factory) {
  const std::string command = "job." + sub;
  std::vector<services::gcp::RequestParam> params;
  params.push_back({"generation", std::to_string(binding.generation)});
  const TaskReply reply = task_request(context, binding, "task.list", params, factory);
  std::vector<StoreEntry> entries;
  read_store(context, entries);
  std::size_t persisted = 0;
  const JsonValue::Array* items = nullptr;
  if (reply.ok) {
    if (reply.result.is_array()) {
      items = &reply.result.items();
    } else if (reply.result.is_object()) {
      const JsonValue* tasks = reply.result.find("tasks");
      if (tasks != nullptr && tasks->is_array()) items = &tasks->items();
    }
  }
  if (items != nullptr) {
    for (const JsonValue& item : *items) {
      if (!item.is_object()) continue;
      const TaskSnapshot task = parse_task(item);
      if (task.task_id.empty()) continue;
      persist(entries, command, task, binding);
      ++persisted;
    }
  }
  if (persisted > 0) write_store(context, entries);
  std::vector<JobRecord> merged;
  for (const StoreEntry& entry : entries) {
    if (entry.record.generation != binding.generation) continue;
    if (entry.record.instance_id != binding.instance_id) continue;
    bool replaced = false;
    for (JobRecord& existing : merged) {
      if (existing.task_id != entry.record.task_id) continue;
      existing = entry.record;
      replaced = true;
      break;
    }
    if (!replaced) merged.push_back(entry.record);
  }
  JsonValue jobs = JsonValue::array();
  for (const JobRecord& record : merged) jobs.push(task_data(record));
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(binding.instance_id));
  data.set("generation", JsonValue::number(binding.generation));
  data.set("jobs", jobs);
  data.set("count", JsonValue::number(static_cast<double>(merged.size())));
  return emit_payload(context, command, std::move(data), true);
}

int run_status(const CommandContext& context, const Binding& binding, const std::string& sub,
               const std::vector<std::string>& positional, const ChannelFactory& factory) {
  const std::string command = "job." + sub;
  const std::string task_id = positional_id(positional);
  if (task_id.empty()) {
    return report_failure(context, command, "job status requires a <task-id>", std::string(), 3, false, true);
  }
  std::vector<StoreEntry> entries;
  read_store(context, entries);
  const JobRecord* previous = persisted_for(entries, task_id, binding.instance_id, binding.generation);
  if (previous != nullptr && record_mismatch(*previous, binding)) {
    return interrupted_record(context, command, task_id, *previous, binding);
  }
  const TaskReply reply = task_request(context, binding, "task.get", task_params(binding, task_id), factory);
  if (!reply.ok) {
    if (reply.gcp_code == kGcpTaskNotFound) return not_found(context, command, task_id, binding, true);
    return report_failure(context, command, reply.message, reply.suggestion, reply.exit_code, reply.request_sent,
                          true);
  }
  const TaskSnapshot task = parse_task(reply.result);
  if (task_mismatch(task, binding)) return interrupted_native(context, command, task_id, binding);
  const JobRecord record = persist(entries, command, task, binding);
  write_store(context, entries);
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(binding.instance_id));
  data.set("generation", JsonValue::number(binding.generation));
  merge_members(data, task_data(task));
  data.set("terminal", JsonValue::boolean(record.terminal));
  return emit_payload(context, command, std::move(data), task.state != "failed" && task.state != "cancelled");
}

int run_wait(const CommandContext& context, const Binding& binding, const std::string& sub,
             const std::vector<std::string>& positional, const ChannelFactory& factory) {
  const std::string command = "job." + sub;
  const std::string task_id = positional_id(positional);
  if (task_id.empty()) {
    return report_failure(context, command, "job wait requires a <task-id>", std::string(), 3, false, true);
  }
  std::vector<StoreEntry> entries;
  read_store(context, entries);
  const JobRecord* previous = persisted_for(entries, task_id, binding.instance_id, binding.generation);
  if (previous != nullptr && record_mismatch(*previous, binding)) {
    return interrupted_record(context, command, task_id, *previous, binding);
  }
  double timeout_millis = 0.0;
  if (!wait_timeout_millis(*context.options, timeout_millis)) {
    return report_failure(context, command, "--timeout must be a positive number of seconds", std::string(), 3,
                          false, true);
  }
  double retries = kDefaultRetries;
  if (!numeric_option(*context.options, "--retries", kDefaultRetries, retries) || !non_negative_integer(retries)) {
    return report_failure(context, command, "--retries must be a non-negative integer", std::string(), 3, false,
                          true);
  }
  const bool detach = context.options->boolean("--detach");
  const std::int64_t deadline = gda::cli::platform::clock_now_millis() + static_cast<std::int64_t>(timeout_millis);
  double reconnects = 0.0;
  std::string last_state;
  for (;;) {
    if (gda::cli::platform::interrupted()) {
      return interrupted_wait(context, command, task_id, binding);
    }
    const TaskReply reply = task_request(context, binding, "task.get", task_params(binding, task_id), factory);
    if (!reply.ok) {
      if (reply.gcp_code == kGcpTaskNotFound) return not_found(context, command, task_id, binding, true);
      if (reply.request_sent && reconnects < retries) {
        reconnects += 1.0;
        progress_line(context, command, "reconnect", task_id);
        continue;
      }
      return report_failure(context, command, reply.message, reply.suggestion, reply.exit_code, reply.request_sent,
                            true);
    }
    const TaskSnapshot task = parse_task(reply.result);
    if (task_mismatch(task, binding)) return interrupted_native(context, command, task_id, binding);
    std::vector<StoreEntry> store;
    read_store(context, store);
    persist(store, command, task, binding);
    write_store(context, store);
    if (task.state != last_state) {
      last_state = task.state;
      progress_line(context, command, task.state, task_id);
    }
    const bool terminal = is_terminal_state(task.state);
    if (terminal || detach) {
      JsonValue data = JsonValue::object();
      data.set("instance_id", JsonValue::string(binding.instance_id));
      data.set("generation", JsonValue::number(binding.generation));
      merge_members(data, task_data(task));
      data.set("terminal", JsonValue::boolean(terminal));
      data.set("detached", JsonValue::boolean(detach));
      data.set("reconnects", JsonValue::number(reconnects));
      return emit_payload(context, command, std::move(data), task.state == "succeeded");
    }
    if (gda::cli::platform::clock_now_millis() >= deadline) {
      JsonValue details = JsonValue::object();
      details.set("instance_id", JsonValue::string(binding.instance_id));
      details.set("generation", JsonValue::number(binding.generation));
      merge_members(details, task_data(task));
      details.set("reconnects", JsonValue::number(reconnects));
      JsonValue data = JsonValue::object();
      merge_members(data, details);
      const std::string message =
          "job " + task_id + " did not finish before the timeout (last state: " + task.state + ").";
      return emit_failure(context, command, std::move(data), "timeout", message, details);
    }
    gda::cli::platform::sleep_millis(kPollIntervalMillis);
  }
}

int run_cancel(const CommandContext& context, const Binding& binding, const std::string& sub,
               const std::vector<std::string>& positional, const ChannelFactory& factory) {
  const std::string command = "job." + sub;
  const std::string task_id = positional_id(positional);
  if (task_id.empty()) {
    return report_failure(context, command, "job cancel requires a <task-id>", std::string(), 3, false, true);
  }
  std::vector<services::gcp::RequestParam> params = task_params(binding, task_id);
  if (!context.options->boolean("--confirm")) {
    return confirmation_required(context, command, kCancelTool, binding.instance_id, params);
  }
  std::string reason = kDefaultCancelReason;
  std::string text;
  if (context.options->text("--reason", text) && !text.empty()) reason = text;
  params.push_back({"reason", reason});
  params.push_back({"confirm", "true"});
  std::vector<StoreEntry> entries;
  read_store(context, entries);
  const JobRecord* previous = persisted_for(entries, task_id, binding.instance_id, binding.generation);
  if (previous != nullptr && record_mismatch(*previous, binding)) {
    return interrupted_record(context, command, task_id, *previous, binding);
  }
  const TaskReply reply = task_request(context, binding, kCancelTool, params, factory);
  if (!reply.ok) {
    if (reply.gcp_code == kGcpTaskNotFound) return not_found(context, command, task_id, binding, false);
    return report_failure(context, command, reply.message, reply.suggestion, reply.exit_code, reply.request_sent,
                          true);
  }
  const TaskSnapshot task = parse_task(reply.result);
  if (task_mismatch(task, binding)) return interrupted_native(context, command, task_id, binding);
  const JobRecord record = persist(entries, command, task, binding);
  write_store(context, entries);
  std::string stage = task.cancel_stage;
  if (!is_cancel_stage(stage)) stage = task.state == "cancelled" ? "completed" : "requested";
  JsonValue data = JsonValue::object();
  data.set("instance_id", JsonValue::string(binding.instance_id));
  data.set("generation", JsonValue::number(binding.generation));
  merge_members(data, task_data(task));
  data.set("cancel_stage", JsonValue::string(stage));
  data.set("cancelled", JsonValue::boolean(task.state == "cancelled"));
  data.set("terminal", JsonValue::boolean(record.terminal));
  return emit_payload(context, command, std::move(data), task.state != "failed");
}

int run_logs(const CommandContext& context, const Binding& binding, const std::string& sub,
             const std::vector<std::string>& positional, const ChannelFactory& factory) {
  const std::string command = "job." + sub;
  std::string flag_task;
  const bool has_flag = context.options->text("--task-id", flag_task) && !flag_task.empty();
  const std::string task_id = has_flag ? flag_task : positional_id(positional);
  double cursor = kDefaultCursor;
  if (!numeric_option(*context.options, "--cursor", kDefaultCursor, cursor) || !non_negative_integer(cursor)) {
    return report_failure(context, command, "--cursor must be a non-negative integer", std::string(), 3, false,
                          true);
  }
  double limit = kDefaultLimit;
  if (!numeric_option(*context.options, "--limit", kDefaultLimit, limit) || !non_negative_integer(limit)) {
    return report_failure(context, command, "--limit must be a non-negative integer", std::string(), 3, false,
                          true);
  }
  std::string event_type;
  if (!context.options->text("--event-type", event_type) || event_type.empty()) event_type = "all";
  std::vector<services::gcp::RequestParam> subscribe_params;
  subscribe_params.push_back({"cursor", integer_text(cursor)});
  subscribe_params.push_back({"event_type", event_type});
  const TaskReply subscribed =
      task_request(context, binding, "events.subscribe", subscribe_params, factory);
  if (!subscribed.ok) {
    if (subscribed.gcp_code == kGcpCursorExpired) {
      return resync_required(context, command, task_id, binding, cursor,
                             "event cursor " + integer_text(cursor) + " expired; re-subscribe from 0.");
    }
    return report_failure(context, command, subscribed.message, subscribed.suggestion, subscribed.exit_code,
                          subscribed.request_sent, true);
  }
  const std::string subscription_id = text_member(subscribed.result, "subscription_id");
  if (subscription_id.empty()) {
    return report_failure(context, command, "the native events.subscribe response has no subscription_id.",
                          std::string(), 2, true, true);
  }
  std::vector<services::gcp::RequestParam> resume_params;
  resume_params.push_back({"subscription_id", subscription_id});
  resume_params.push_back({"limit", integer_text(limit)});
  const TaskReply resumed = task_request(context, binding, "events.resume", resume_params, factory);
  if (!resumed.ok) {
    if (resumed.gcp_code == kGcpCursorExpired) {
      return resync_required(context, command, task_id, binding, cursor,
                             "event cursor expired during resume; re-subscribe from 0.");
    }
    return report_failure(context, command, resumed.message, resumed.suggestion, resumed.exit_code,
                          resumed.request_sent, true);
  }
  std::vector<EventSnapshot> page;
  const JsonValue* events_field = resumed.result.is_object() ? resumed.result.find("events") : nullptr;
  if (events_field != nullptr && events_field->is_array()) {
    for (const JsonValue& item : events_field->items()) page.push_back(parse_event(item));
  }
  double next_cursor = 0.0;
  if (!page.empty()) next_cursor = page.back().seq + 1.0;
  const double delivered = number_member(resumed.result, "delivered");
  JsonValue events = JsonValue::array();
  double count = 0.0;
  for (const EventSnapshot& event : page) {
    if (!task_id.empty() && event.task_id != task_id) continue;
    events.push(event_data(event));
    count += 1.0;
  }
  if (!task_id.empty()) {
    std::vector<StoreEntry> entries;
    read_store(context, entries);
    const JobRecord* existing = persisted_for(entries, task_id, binding.instance_id, binding.generation);
    if (existing != nullptr && !record_mismatch(*existing, binding)) {
      JobRecord updated = *existing;
      updated.cursor = next_cursor;
      updated.has_cursor = true;
      updated.updated_at = now_iso();
      store_put(entries, key_of(updated.instance_id, updated.generation, updated.task_id), updated);
      write_store(context, entries);
    }
  }
  JsonValue data = JsonValue::object();
  data.set("task_id", JsonValue::string(task_id));
  data.set("instance_id", JsonValue::string(binding.instance_id));
  data.set("generation", JsonValue::number(binding.generation));
  data.set("cursor", JsonValue::number(cursor));
  data.set("next_cursor", JsonValue::number(next_cursor));
  data.set("delivered", JsonValue::number(delivered));
  data.set("events", std::move(events));
  data.set("count", JsonValue::number(count));
  data.set("detached", JsonValue::boolean(context.options->boolean("--detach")));
  return emit_payload(context, command, std::move(data), true);
}

}  // namespace

int job_sequence(const CommandContext& context, const std::string& sub, const std::vector<std::string>& positional,
                 const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  if (sub == "get" || sub == "clean") {
    return report_failure(context, "job." + sub, kJobUsage, std::string(), 3, false, true);
  }
  if (sub != "list" && sub != "status" && sub != "wait" && sub != "cancel" && sub != "logs") {
    return report_failure(context, "job." + sub, kUnknownJob, std::string(), 3, false, true);
  }
  const target::TargetResult resolution =
      target::resolve_native_target(selector_from(options), context.targets, context.cwd, context.plugin_root);
  if (!resolution.ok) {
    return report_failure(context, "job." + sub, resolution.failure.message, resolution.failure.suggestion,
                          resolution.failure.exit_code, false, true);
  }
  if (!resolution.target.has_endpoint) {
    return report_failure(context, "job." + sub, kNoEndpoint, std::string(), 2, false, true);
  }
  Binding binding;
  binding.target = resolution.target;
  binding.instance_id = native_identity(resolution.target);
  double generation = 0.0;
  if (!numeric_option(options, "--generation", 0.0, generation) || !non_negative_integer(generation) ||
      generation > kMaxGeneration) {
    return report_failure(context, "job." + sub, "--generation must be a non-negative integer", std::string(), 3,
                          false, true);
  }
  binding.generation = static_cast<int>(generation);
  if (sub == "list") return run_list(context, binding, sub, factory);
  if (sub == "status") return run_status(context, binding, sub, positional, factory);
  if (sub == "wait") return run_wait(context, binding, sub, positional, factory);
  if (sub == "cancel") return run_cancel(context, binding, sub, positional, factory);
  return run_logs(context, binding, sub, positional, factory);
}

}  // namespace app
}  // namespace cli
}  // namespace gda
