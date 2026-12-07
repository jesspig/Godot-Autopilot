#include "app/commands/trace.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

#include "app/output.hpp"
#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

struct TraceRecord {
  JsonValue raw;
  std::string kind;
  std::string tool;
  std::string name;
  std::string error_code;
  std::string trace_id;
  double duration_ms = -1.0;
  double wall_end_ms = 0.0;
  double seq = 0.0;
  bool ok = true;
  bool retried = false;
};

const JsonValue* member(const JsonValue& value, std::string_view key) {
  if (!value.is_object()) return nullptr;
  return value.find(key);
}

std::string string_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

double number_member(const JsonValue& value, std::string_view key, double fallback) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_number()) return fallback;
  return field->as_number();
}

bool bool_member(const JsonValue& value, std::string_view key, bool fallback) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_boolean()) return fallback;
  return field->as_boolean();
}

std::vector<std::string> list_files(const std::string& directory, const std::string& suffix) {
  std::vector<std::string> files;
  std::string error;
  std::vector<std::string> entries;
  if (!gda::cli::platform::fs_list_directory(directory, entries, error)) return files;
  for (const std::string& entry : entries) {
    if (entry.size() < suffix.size()) continue;
    if (entry.compare(entry.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
    files.push_back(gda::cli::platform::path_join(directory, entry));
  }
  return files;
}

void read_json_lines(const std::string& file, std::vector<TraceRecord>& out) {
  std::string text;
  std::string error;
  if (!gda::cli::platform::fs_read_file(file, text, error)) return;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t end = text.find('\n', start);
    const std::string line = end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    if (!line.empty()) {
      JsonValue parsed;
      std::string parse_error;
      if (gda::cli::model::parse_json(line, parsed, parse_error) && parsed.is_object()) {
        TraceRecord record;
        record.raw = parsed;
        record.kind = string_member(parsed, "kind");
        record.tool = string_member(parsed, "tool");
        if (record.tool.empty()) record.tool = string_member(parsed, "name");
        record.name = string_member(parsed, "name");
        record.error_code = string_member(parsed, "error_code");
        record.trace_id = string_member(parsed, "trace_id");
        record.duration_ms = number_member(parsed, "duration_ms", -1.0);
        record.wall_end_ms = number_member(parsed, "wall_end_ms", 0.0);
        record.seq = number_member(parsed, "seq", 0.0);
        record.ok = bool_member(parsed, "ok", true);
        record.retried = member(parsed, "retry_of") != nullptr;
        out.push_back(std::move(record));
      }
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
}

std::vector<TraceRecord> read_records(const CommandContext& context) {
  std::vector<TraceRecord> records;
  for (const std::string& file :
       list_files(gda::cli::platform::path_join(context.plugin_root, "cli/traces"), ".jsonl")) {
    read_json_lines(file, records);
  }
  const std::string projects = gda::cli::platform::path_join(context.plugin_root, "projects");
  std::vector<std::string> entries;
  std::string error;
  if (gda::cli::platform::fs_list_directory(projects, entries, error)) {
    for (const std::string& entry : entries) {
      const std::string directory =
          gda::cli::platform::path_join(gda::cli::platform::path_join(projects, entry), "traces");
      for (const std::string& file : list_files(directory, ".jsonl")) read_json_lines(file, records);
    }
  }
  std::sort(records.begin(), records.end(), [](const TraceRecord& left, const TraceRecord& right) {
    if (left.wall_end_ms != right.wall_end_ms) return left.wall_end_ms < right.wall_end_ms;
    return left.seq < right.seq;
  });
  return records;
}

int parse_limit(const CommandContext& context) {
  std::string text;
  if (!context.options->option_text("limitText", text) || text.empty()) return 50;
  char* end = nullptr;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (end == nullptr || *end != '\0' || value < 0) return 50;
  return static_cast<int>(value);
}

model::EnvelopeMeta trace_meta() {
  model::EnvelopeMeta meta;
  meta.extra.push_back({"trace_id", JsonValue::string("")});
  return meta;
}

JsonValue page_payload(const std::vector<TraceRecord>& records, int limit, double& next_cursor) {
  JsonValue events = JsonValue::array();
  const std::size_t begin = 0;
  const std::size_t end = limit == 0 ? records.size() : std::min(records.size(), static_cast<std::size_t>(limit));
  for (std::size_t index = begin; index < end; ++index) events.push(records[index].raw);
  next_cursor = static_cast<double>(end);
  JsonValue payload = JsonValue::object();
  payload.set("events", std::move(events));
  payload.set("next_cursor", JsonValue::number(next_cursor));
  payload.set("limit", JsonValue::number(limit));
  payload.set("count", JsonValue::number(static_cast<double>(end - begin)));
  return payload;
}

double percentile(const std::vector<double>& sorted, double fraction) {
  if (sorted.empty()) return 0.0;
  std::size_t index = static_cast<std::size_t>(fraction * (sorted.size() - 1));
  if (index >= sorted.size()) index = sorted.size() - 1;
  return sorted[index];
}

}  // namespace

int trace_list(const CommandContext& context) {
  const std::vector<TraceRecord> records = read_records(context);
  double cursor = 0.0;
  JsonValue payload = page_payload(records, parse_limit(context), cursor);
  write_payload_meta(context, std::move(payload), "trace.list", true, trace_meta());
  return 0;
}

int trace_show(const CommandContext& context, const std::vector<std::string>& positional) {
  if (positional.empty()) {
    return report_failure(context, "trace.show", "trace show requires a <trace_id>", std::string(), 3, false, true);
  }
  std::vector<TraceRecord> records;
  for (const TraceRecord& record : read_records(context)) {
    if (record.trace_id == positional[0]) records.push_back(record);
  }
  double cursor = 0.0;
  JsonValue payload = page_payload(records, parse_limit(context), cursor);
  write_payload_meta(context, std::move(payload), "trace.show", true, trace_meta());
  return 0;
}

int trace_slow(const CommandContext& context) {
  std::vector<TraceRecord> records = read_records(context);
  std::sort(records.begin(), records.end(), [](const TraceRecord& left, const TraceRecord& right) {
    return left.duration_ms > right.duration_ms;
  });
  double cursor = 0.0;
  JsonValue payload = page_payload(records, parse_limit(context), cursor);
  write_payload_meta(context, std::move(payload), "trace.slow", true, trace_meta());
  return 0;
}

int trace_failures(const CommandContext& context) {
  std::vector<TraceRecord> records;
  for (const TraceRecord& record : read_records(context)) {
    if (!record.ok) records.push_back(record);
  }
  double cursor = 0.0;
  JsonValue payload = page_payload(records, parse_limit(context), cursor);
  write_payload_meta(context, std::move(payload), "trace.failures", true, trace_meta());
  return 0;
}

int trace_summary(const CommandContext& context) {
  const std::vector<TraceRecord> records = read_records(context);
  std::vector<double> durations;
  std::vector<const TraceRecord*> calls;
  std::vector<const TraceRecord*> failures;
  for (const TraceRecord& record : records) {
    if (record.kind != "tool_call") continue;
    calls.push_back(&record);
    if (record.duration_ms >= 0.0) durations.push_back(record.duration_ms);
    if (!record.ok) failures.push_back(&record);
  }
  std::sort(durations.begin(), durations.end());
  JsonValue summary = JsonValue::object();
  summary.set("schema_version", JsonValue::number(4));
  summary.set("calls", JsonValue::number(static_cast<double>(calls.size())));
  summary.set("succeeded", JsonValue::number(static_cast<double>(calls.size() - failures.size())));
  summary.set("failed", JsonValue::number(static_cast<double>(failures.size())));
  if (calls.empty()) {
    summary.set("success_rate", JsonValue::null_value());
    JsonValue latency = JsonValue::object();
    latency.set("p50", JsonValue::null_value());
    latency.set("p95", JsonValue::null_value());
    latency.set("p99", JsonValue::null_value());
    latency.set("max", JsonValue::null_value());
    summary.set("latency_ms", std::move(latency));
    JsonValue split = JsonValue::object();
    split.set("queue_wait", JsonValue::null_value());
    split.set("dispatch_wait", JsonValue::null_value());
    split.set("exec", JsonValue::null_value());
    split.set("serialize", JsonValue::null_value());
    summary.set("latency_split_ms", std::move(split));
  } else {
    summary.set("success_rate",
                JsonValue::number(static_cast<double>(calls.size() - failures.size()) / calls.size()));
    JsonValue latency = JsonValue::object();
    latency.set("p50", JsonValue::number(percentile(durations, 0.5)));
    latency.set("p95", JsonValue::number(percentile(durations, 0.95)));
    latency.set("p99", JsonValue::number(percentile(durations, 0.99)));
    latency.set("max", JsonValue::number(durations.empty() ? 0.0 : durations.back()));
    summary.set("latency_ms", std::move(latency));
    JsonValue split = JsonValue::object();
    split.set("queue_wait", JsonValue::null_value());
    split.set("dispatch_wait", JsonValue::null_value());
    split.set("exec", JsonValue::null_value());
    split.set("serialize", JsonValue::null_value());
    summary.set("latency_split_ms", std::move(split));
  }
  summary.set("top_tools", JsonValue::array());
  summary.set("top_errors", JsonValue::array());
  int retries = 0;
  for (const TraceRecord* record : calls) {
    if (record->retried) ++retries;
  }
  summary.set("retries", JsonValue::number(retries));
  if (calls.empty()) {
    summary.set("read_after_write_ratio", JsonValue::null_value());
  } else {
    summary.set("read_after_write_ratio", JsonValue::null_value());
  }
  JsonValue payload = JsonValue::object();
  payload.set("summary", std::move(summary));
  write_payload_meta(context, std::move(payload), "trace.summary", true, trace_meta());
  return 0;
}

int trace_export(const CommandContext& context, const std::vector<std::string>& positional) {
  (void)positional;
  const std::vector<TraceRecord> records = read_records(context);
  std::string format;
  if (!context.options->option_text("exportFormat", format) || format.empty()) format = "jsonl";
  std::string output;
  for (const TraceRecord& record : records) {
    output += record.raw.dump_compact();
    output.push_back('\n');
  }
  std::string target_path;
  if (context.options->option_text("pathText", target_path) && !target_path.empty()) {
    std::string error;
    if (!gda::cli::platform::fs_write_file(gda::cli::platform::path_absolute(target_path), output, error)) {
      return report_failure(context, "trace.export", error, std::string(), 2, false, false);
    }
    return 0;
  }
  gda::cli::platform::write_stdout(output);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
