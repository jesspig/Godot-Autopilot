#include "app/commands/trace.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <map>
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
  std::string span_id;
  std::string event_id;
  std::string source;
  std::string transport;
  std::string retry_of;
  double duration_ms = 0.0;
  double wall_start_ms = 0.0;
  double wall_end_ms = 0.0;
  double seq = 0.0;
  double attempt = 0.0;
  double queue_wait_ms = 0.0;
  double dispatch_wait_ms = 0.0;
  double exec_ms = 0.0;
  double serialize_ms = 0.0;
  bool ok = true;
  bool has_ok = false;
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

double number_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_number()) return 0.0;
  return field->as_number();
}

bool bool_member(const JsonValue& value, std::string_view key, bool& found) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_boolean()) {
    found = false;
    return false;
  }
  found = true;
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
    std::string line = end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty()) {
      JsonValue parsed;
      std::string parse_error;
      if (gda::cli::model::parse_json(line, parsed, parse_error) && parsed.is_object()) {
        TraceRecord record;
        record.raw = parsed;
        record.kind = string_member(parsed, "kind");
        record.tool = string_member(parsed, "tool");
        record.name = string_member(parsed, "name");
        record.error_code = string_member(parsed, "error_code");
        record.trace_id = string_member(parsed, "trace_id");
        record.span_id = string_member(parsed, "span_id");
        record.event_id = string_member(parsed, "event_id");
        record.source = string_member(parsed, "source");
        record.transport = string_member(parsed, "transport");
        record.retry_of = string_member(parsed, "retry_of");
        record.duration_ms = number_member(parsed, "duration_ms");
        record.wall_start_ms = number_member(parsed, "wall_start_ms");
        record.wall_end_ms = number_member(parsed, "wall_end_ms");
        record.seq = number_member(parsed, "seq");
        record.attempt = number_member(parsed, "attempt");
        record.queue_wait_ms = number_member(parsed, "queue_wait_ms");
        record.dispatch_wait_ms = number_member(parsed, "dispatch_wait_ms");
        record.exec_ms = number_member(parsed, "exec_ms");
        record.serialize_ms = number_member(parsed, "serialize_ms");
        record.ok = bool_member(parsed, "ok", record.has_ok);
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

bool is_tool_call(const TraceRecord& record) {
  return record.kind == "tool_call" || !record.tool.empty();
}

std::string tool_of(const TraceRecord& record) { return record.tool.empty() ? record.name : record.tool; }

JsonValue compact(const TraceRecord& record) {
  JsonValue value = JsonValue::object();
  value.set("seq", JsonValue::number(record.seq));
  value.set("trace_id", JsonValue::string(record.trace_id));
  value.set("span_id", JsonValue::string(record.span_id));
  value.set("event_id", JsonValue::string(record.event_id));
  value.set("source", JsonValue::string(record.source));
  value.set("transport", JsonValue::string(record.transport));
  value.set("tool", JsonValue::string(tool_of(record)));
  value.set("ok", JsonValue::boolean(record.ok));
  value.set("error_code", JsonValue::string(record.error_code));
  value.set("duration_ms", JsonValue::number(record.duration_ms));
  value.set("queue_wait_ms", JsonValue::number(record.queue_wait_ms));
  value.set("dispatch_wait_ms", JsonValue::number(record.dispatch_wait_ms));
  value.set("exec_ms", JsonValue::number(record.exec_ms));
  value.set("serialize_ms", JsonValue::number(record.serialize_ms));
  value.set("retry_of", JsonValue::string(record.retry_of));
  value.set("attempt", JsonValue::number(record.attempt));
  value.set("wall_start_ms", JsonValue::number(record.wall_start_ms));
  value.set("wall_end_ms", JsonValue::number(record.wall_end_ms));
  return value;
}

int count_option(const CommandContext& context, const std::string& key, int fallback) {
  std::string text;
  if (!context.options->option_text(key, text) || text.empty()) return fallback;
  char* end = nullptr;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (end == nullptr || *end != '\0' || value < 0) {
    return -1;
  }
  return static_cast<int>(value);
}

struct Page {
  std::vector<JsonValue> events;
  int next_cursor = 0;
  int limit = 50;
  int count = 0;
};

bool paginate(const CommandContext& context, const std::vector<JsonValue>& items, int fallback, Page& page,
              std::string& error) {
  const int cursor = count_option(context, "cursor", 0);
  if (cursor < 0) {
    error = "--cursor must be a non-negative integer";
    return false;
  }
  const int limit = count_option(context, "limitText", fallback);
  if (limit < 0) {
    error = "--limit must be a non-negative integer";
    return false;
  }
  const std::size_t start = std::min(static_cast<std::size_t>(cursor), items.size());
  const std::size_t end = limit == 0 ? start : std::min(items.size(), start + static_cast<std::size_t>(limit));
  page.events.clear();
  for (std::size_t index = start; index < end; ++index) page.events.push_back(items[index]);
  page.next_cursor = static_cast<int>(end);
  page.limit = limit;
  page.count = static_cast<int>(end - start);
  return true;
}

double round_digits(double value, int digits) {
  const double factor = std::pow(10.0, digits);
  return std::round(value * factor) / factor;
}

double percentile(const std::vector<double>& sorted, double ratio) {
  if (sorted.empty()) return 0.0;
  double index = std::ceil(sorted.size() * ratio) - 1.0;
  if (index < 0.0) index = 0.0;
  if (index > static_cast<double>(sorted.size() - 1)) index = static_cast<double>(sorted.size() - 1);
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
  std::sort(entries.begin(), entries.end(), [](const std::pair<std::string, double>& left,
                                               const std::pair<std::string, double>& right) {
    if (left.second != right.second) return left.second > right.second;
    return left.first < right.first;
  });
  JsonValue array = JsonValue::array();
  std::size_t limit = entries.size() < 10 ? entries.size() : 10;
  for (std::size_t index = 0; index < limit; ++index) {
    JsonValue entry = JsonValue::object();
    entry.set("name", JsonValue::string(entries[index].first));
    entry.set("count", JsonValue::number(entries[index].second));
    array.push(std::move(entry));
  }
  return array;
}

bool slow_threshold(const CommandContext& context, double& threshold, std::string& error) {
  std::string text;
  threshold = 1000.0;
  if (!context.options->option_text("slowText", text) || text.empty()) return true;
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  if (end == nullptr || *end != '\0' || value < 0.0) {
    error = "--slow must be a non-negative number";
    return false;
  }
  threshold = value;
  return true;
}

model::EnvelopeMeta trace_meta() {
  model::EnvelopeMeta meta;
  meta.extra.push_back({"trace_id", JsonValue::string("")});
  return meta;
}

void write_page(const CommandContext& context, const std::string& command, const Page& page) {
  JsonValue payload = JsonValue::object();
  payload.set("schema_version", JsonValue::number(1));
  payload.set("ok", JsonValue::boolean(true));
  payload.set("command", JsonValue::string(command));
  JsonValue data = JsonValue::object();
  JsonValue events = JsonValue::array();
  for (const JsonValue& event : page.events) events.push(event);
  data.set("events", std::move(events));
  data.set("next_cursor", JsonValue::number(page.next_cursor));
  data.set("limit", JsonValue::number(page.limit));
  data.set("count", JsonValue::number(page.count));
  payload.set("data", std::move(data));
  payload.set("meta", JsonValue::object());
  payload.set("warnings", JsonValue::array());
  model::EnvelopeMeta meta = trace_meta();
  meta.instance_id.clear();
  write_payload_meta(context, std::move(payload), command, true, meta);
}

}  // namespace

int trace_list(const CommandContext& context) {
  std::vector<JsonValue> events;
  for (const TraceRecord& record : read_records(context)) {
    if (is_tool_call(record)) events.push_back(compact(record));
  }
  Page page;
  std::string error;
  if (!paginate(context, events, 50, page, error)) {
    return report_failure(context, "trace.list", error, std::string(), 3, false, true);
  }
  write_page(context, "trace.list", page);
  return 0;
}

int trace_show(const CommandContext& context, const std::vector<std::string>& positional) {
  if (positional.empty() || positional[0].empty()) {
    return report_failure(context, "trace.show", "trace show requires a <trace_id>", std::string(), 3, false,
                          true);
  }
  std::vector<JsonValue> events;
  for (const TraceRecord& record : read_records(context)) {
    if (record.trace_id == positional[0]) events.push_back(compact(record));
  }
  Page page;
  std::string error;
  if (!paginate(context, events, 50, page, error)) {
    return report_failure(context, "trace.show", error, std::string(), 3, false, true);
  }
  write_page(context, "trace.show", page);
  return 0;
}

int trace_slow(const CommandContext& context) {
  double threshold = 1000.0;
  std::string error;
  if (!slow_threshold(context, threshold, error)) {
    return report_failure(context, "trace.slow", error, std::string(), 3, false, true);
  }
  std::vector<JsonValue> events;
  for (const TraceRecord& record : read_records(context)) {
    if (!is_tool_call(record)) continue;
    if (record.duration_ms < threshold) continue;
    events.push_back(compact(record));
  }
  Page page;
  if (!paginate(context, events, 50, page, error)) {
    return report_failure(context, "trace.slow", error, std::string(), 3, false, true);
  }
  write_page(context, "trace.slow", page);
  return 0;
}

int trace_failures(const CommandContext& context) {
  std::vector<JsonValue> events;
  for (const TraceRecord& record : read_records(context)) {
    if (!is_tool_call(record)) continue;
    if (!record.has_ok || record.ok) continue;
    events.push_back(compact(record));
  }
  Page page;
  std::string error;
  if (!paginate(context, events, 50, page, error)) {
    return report_failure(context, "trace.failures", error, std::string(), 3, false, true);
  }
  write_page(context, "trace.failures", page);
  return 0;
}

int trace_summary(const CommandContext& context) {
  const std::vector<TraceRecord> records = read_records(context);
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
    const std::string tool = tool_of(record);
    if (!tool.empty()) tool_counts[tool] += 1.0;
  }
  std::sort(durations.begin(), durations.end());
  for (const TraceRecord* record : failures) {
    const std::string code = record->error_code.empty() ? "unknown" : record->error_code;
    error_counts[code] += 1.0;
  }
  int retries = 0;
  for (const TraceRecord* record : calls) {
    if (!record->retry_of.empty()) ++retries;
  }
  std::vector<const TraceRecord*> ordered = calls;
  std::sort(ordered.begin(), ordered.end(), [](const TraceRecord* left, const TraceRecord* right) {
    return left->wall_end_ms < right->wall_end_ms;
  });
  int write_calls = 0;
  int read_after_write = 0;
  for (std::size_t index = 0; index < ordered.size(); ++index) {
    const std::string tool = ordered[index]->tool;
    if (!is_write_tool(tool)) continue;
    ++write_calls;
    if (index + 1 < ordered.size() && is_read_tool(ordered[index + 1]->tool)) ++read_after_write;
  }
  JsonValue summary = JsonValue::object();
  summary.set("schema_version", JsonValue::number(4));
  summary.set("calls", JsonValue::number(static_cast<double>(calls.size())));
  summary.set("succeeded", JsonValue::number(static_cast<double>(calls.size() - failures.size())));
  summary.set("failed", JsonValue::number(static_cast<double>(failures.size())));
  if (calls.empty()) {
    summary.set("success_rate", JsonValue::null_value());
  } else {
    summary.set("success_rate",
                JsonValue::number(round_digits(static_cast<double>(calls.size() - failures.size()) /
                                                   static_cast<double>(calls.size()), 4)));
  }
  JsonValue latency = JsonValue::object();
  if (durations.empty()) {
    latency.set("p50", JsonValue::null_value());
    latency.set("p95", JsonValue::null_value());
    latency.set("p99", JsonValue::null_value());
    latency.set("max", JsonValue::null_value());
  } else {
    latency.set("p50", JsonValue::number(percentile(durations, 0.5)));
    latency.set("p95", JsonValue::number(percentile(durations, 0.95)));
    latency.set("p99", JsonValue::number(percentile(durations, 0.99)));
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
                                                   static_cast<double>(write_calls), 4)));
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
  Page page;
  std::string error;
  std::vector<JsonValue> raw;
  for (const TraceRecord& record : records) raw.push_back(record.raw);
  if (!paginate(context, raw, 0, page, error)) {
    return report_failure(context, "trace.export", error, std::string(), 3, false, true);
  }
  if (format == "jsonl") {
    std::string text;
    for (const JsonValue& event : page.events) {
      text += event.dump_compact();
      text.push_back('\n');
    }
    gda::cli::platform::write_stdout(text);
    return 0;
  }
  if (format == "otlp") {
    JsonValue spans = JsonValue::array();
    for (const JsonValue& event : page.events) {
      TraceRecord record;
      record.trace_id = string_member(event, "trace_id");
      record.span_id = string_member(event, "span_id");
      record.tool = string_member(event, "tool");
      record.name = string_member(event, "name");
      record.source = string_member(event, "source");
      record.error_code = string_member(event, "error_code");
      record.duration_ms = number_member(event, "duration_ms");
      record.wall_start_ms = number_member(event, "wall_start_ms");
      record.wall_end_ms = number_member(event, "wall_end_ms");
      record.ok = bool_member(event, "ok", record.has_ok);
      const double start = record.wall_start_ms != 0.0 ? record.wall_start_ms : record.wall_end_ms;
      JsonValue span = JsonValue::object();
      span.set("traceId", JsonValue::string(record.trace_id));
      span.set("spanId", JsonValue::string(record.span_id));
      span.set("parentSpanId", JsonValue::string(string_member(event, "parent_span")));
      span.set("name", JsonValue::string(tool_of(record).empty() ? std::string("event") : tool_of(record)));
      span.set("kind", JsonValue::number(1));
      span.set("startTimeUnixNano", JsonValue::string(std::to_string(static_cast<long long>(start * 1000000.0))));
      span.set("endTimeUnixNano",
               JsonValue::string(std::to_string(static_cast<long long>((start + record.duration_ms) * 1000000.0))));
      JsonValue attributes = JsonValue::array();
      JsonValue source_attr = JsonValue::object();
      source_attr.set("key", JsonValue::string("gda.source"));
      JsonValue source_value = JsonValue::object();
      source_value.set("stringValue", JsonValue::string(record.source));
      source_attr.set("value", std::move(source_value));
      attributes.push(std::move(source_attr));
      JsonValue ok_attr = JsonValue::object();
      ok_attr.set("key", JsonValue::string("gda.ok"));
      JsonValue ok_value = JsonValue::object();
      ok_value.set("boolValue", JsonValue::boolean(record.ok));
      ok_attr.set("value", std::move(ok_value));
      attributes.push(std::move(ok_attr));
      JsonValue error_attr = JsonValue::object();
      error_attr.set("key", JsonValue::string("gda.error_code"));
      JsonValue error_value = JsonValue::object();
      error_value.set("stringValue", JsonValue::string(record.error_code));
      error_attr.set("value", std::move(error_value));
      attributes.push(std::move(error_attr));
      span.set("attributes", std::move(attributes));
      JsonValue status = JsonValue::object();
      status.set("code", JsonValue::number(record.ok ? 1 : 2));
      span.set("status", std::move(status));
      spans.push(std::move(span));
    }
    JsonValue scope = JsonValue::object();
    scope.set("name", JsonValue::string("gda.trace"));
    JsonValue scope_span = JsonValue::object();
    scope_span.set("scope", std::move(scope));
    scope_span.set("spans", std::move(spans));
    JsonValue scope_spans = JsonValue::array();
    scope_spans.push(std::move(scope_span));
    JsonValue resource = JsonValue::object();
    JsonValue resource_attr = JsonValue::object();
    resource_attr.set("key", JsonValue::string("service.name"));
    JsonValue resource_value = JsonValue::object();
    resource_value.set("stringValue", JsonValue::string("godot-autopilot"));
    resource_attr.set("value", std::move(resource_value));
    JsonValue resource_attributes = JsonValue::array();
    resource_attributes.push(std::move(resource_attr));
    resource.set("attributes", std::move(resource_attributes));
    JsonValue resource_span = JsonValue::object();
    resource_span.set("resource", std::move(resource));
    resource_span.set("scopeSpans", std::move(scope_spans));
    JsonValue resource_spans = JsonValue::array();
    resource_spans.push(std::move(resource_span));
    JsonValue payload = JsonValue::object();
    payload.set("resourceSpans", std::move(resource_spans));
    write_payload(context, std::move(payload), "trace.export", true);
    return 0;
  }
  return report_failure(context, "trace.export",
                        "trace export --format must be jsonl or otlp, got: " + format, std::string(), 3, false,
                        true);
}

}  // namespace app
}  // namespace cli
}  // namespace gda
