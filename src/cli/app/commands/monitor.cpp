#include "app/commands/monitor.hpp"

#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "app/commands/helpers.hpp"
#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "services/monitor/analyze.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

constexpr double kDefaultSlowMs = 33.3;
constexpr int kDefaultLimit = 50;

JsonValue series_value(const services::monitor::SeriesStat& stat) {
  JsonValue entry = JsonValue::object();
  entry.set("name", JsonValue::string(stat.name));
  entry.set("type", JsonValue::string(stat.type));
  entry.set("samples", JsonValue::number(static_cast<double>(stat.samples)));
  entry.set("min", JsonValue::number(stat.min));
  entry.set("max", JsonValue::number(stat.max));
  entry.set("avg", JsonValue::number(stat.avg));
  entry.set("p50", JsonValue::number(stat.p50));
  entry.set("p95", JsonValue::number(stat.p95));
  entry.set("p99", JsonValue::number(stat.p99));
  entry.set("first", JsonValue::number(stat.first));
  entry.set("last", JsonValue::number(stat.last));
  entry.set("delta", JsonValue::number(stat.delta));
  return entry;
}

bool option_number(const spec::OptionsView& options, const std::string& flag, double& out) {
  const std::vector<spec::OptionValue>& values = options.values();
  for (std::size_t index = values.size(); index > 0; --index) {
    const spec::OptionValue& value = values[index - 1];
    if (value.name != flag) continue;
    if (value.type == spec::FlagType::kNumber) {
      out = value.number;
      return true;
    }
    char* end = nullptr;
    const double parsed = std::strtod(value.text.c_str(), &end);
    if (end == nullptr || *end != '\0' || !std::isfinite(parsed)) return false;
    out = parsed;
    return true;
  }
  return false;
}

std::string session_id_of(const JsonValue& record) {
  for (const char* key : {"session_id", "sessionId", "id"}) {
    const JsonValue* value = record.find(key);
    if (value != nullptr && value->is_string() && !value->as_string().empty()) return value->as_string();
  }
  return std::string();
}

JsonValue normalize_session(const JsonValue& record) {
  JsonValue out = record.is_object() ? record : JsonValue::object();
  out.set("session_id", JsonValue::string(session_id_of(out)));
  return out;
}

std::string png_path(std::string path) {
  if (path.empty()) return path;
  if (path.size() >= 4) {
    std::string suffix = path.substr(path.size() - 4);
    for (char& ch : suffix) {
      if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    if (suffix == ".png") return path;
  }
  return path + ".png";
}

int dispatch_tool(const CommandContext& context, const std::string& command,
                  const std::vector<services::gcp::RequestParam>& params, const ChannelFactory& factory,
                  JsonValue& result) {
  const spec::OptionsView& options = *context.options;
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
  const NativeCall call = native_tool_call(resolution.target.endpoint, "game_monitor", params,
                                           native_identity(resolution.target),
                                           request_timeout_millis(options), factory);
  if (!call.ok) {
    return report_failure(context, command, call.message, call.suggestion, call.exit_code, call.request_sent, true);
  }
  result = call.result;
  return 0;
}

}  // namespace

int monitor_report_file(const CommandContext& context, const std::string& file) {
  const spec::OptionsView& options = *context.options;
  double slow_ms = kDefaultSlowMs;
  double requested = 0.0;
  if (option_number(options, "--slow", requested) && requested >= 0.0) slow_ms = requested;
  services::monitor::MonitorReport report;
  std::string error;
  if (!services::monitor::analyze_monitor_file(file, slow_ms, report, error)) {
    return report_failure(context, "monitor.report", "cannot read the monitor capture: " + error,
                          "Pass --input-file with a monitor JSONL capture written by the plugin.", 1, false,
                          false);
  }
  JsonValue frame = JsonValue::object();
  frame.set("avg_ms", JsonValue::number(report.frame_avg_ms));
  frame.set("p95_ms", JsonValue::number(report.frame_p95_ms));
  frame.set("p99_ms", JsonValue::number(report.frame_p99_ms));
  frame.set("max_ms", JsonValue::number(report.frame_max_ms));
  frame.set("slow_frames", JsonValue::number(static_cast<double>(report.slow_frames)));
  JsonValue series = JsonValue::array();
  for (const services::monitor::SeriesStat& stat : report.series) series.push(series_value(stat));
  JsonValue payload = JsonValue::object();
  payload.set("session_id", JsonValue::string(report.session_id));
  payload.set("frames", JsonValue::number(static_cast<double>(report.frames)));
  payload.set("duration_ms", JsonValue::number(report.duration_ms));
  payload.set("frame", std::move(frame));
  payload.set("series", std::move(series));
  write_payload(context, std::move(payload), "monitor.report", true);
  return 0;
}

int monitor_command(const CommandContext& context, const std::string& sub,
                    const std::vector<std::string>& positional, const ChannelFactory& factory) {
  const spec::OptionsView& options = *context.options;
  const std::string command = "monitor." + sub;
  if (sub == "sessions") {
    double cursor_value = 0.0;
    double limit_value = static_cast<double>(kDefaultLimit);
    if (option_number(options, "--cursor", cursor_value) && (cursor_value < 0.0 || std::floor(cursor_value) != cursor_value)) {
      return report_failure(context, command, "--cursor must be a non-negative integer", std::string(), 3, false,
                            true);
    }
    if (option_number(options, "--limit", limit_value) && (limit_value < 0.0 || std::floor(limit_value) != limit_value)) {
      return report_failure(context, command, "--limit must be a non-negative integer", std::string(), 3, false,
                            true);
    }
    JsonValue result;
    const int code = dispatch_tool(context, command, {{"action", "sessions", ""}}, factory, result);
    if (code != 0) return code;
    const JsonValue* sessions = result.find("sessions");
    JsonValue page = JsonValue::array();
    std::size_t total = 0;
    if (sessions != nullptr && sessions->is_array()) total = sessions->items().size();
    const std::size_t start = cursor_value < static_cast<double>(total) ? static_cast<std::size_t>(cursor_value) : total;
    const std::size_t limit = static_cast<std::size_t>(limit_value);
    const std::size_t end = limit == 0 ? start : (start + limit < total ? start + limit : total);
    if (sessions != nullptr && sessions->is_array()) {
      for (std::size_t index = start; index < end; ++index) page.push(normalize_session(sessions->items()[index]));
    }
    JsonValue payload = JsonValue::object();
    payload.set("sessions", std::move(page));
    payload.set("next_cursor", JsonValue::number(static_cast<double>(end)));
    payload.set("limit", JsonValue::number(static_cast<double>(limit)));
    payload.set("count", JsonValue::number(static_cast<double>(end - start)));
    write_payload(context, std::move(payload), command, true);
    return 0;
  }
  if (sub == "export") {
    if (positional.empty()) {
      return report_failure(context, command, "monitor export requires a <session>", std::string(), 3, false, true);
    }
    JsonValue result;
    const int code = dispatch_tool(context, command, {{"action", "export", ""}, {"session", positional[0], ""}},
                                   factory, result);
    if (code != 0) return code;
    std::string image;
    const JsonValue* image_value = result.find("image_path");
    if (image_value == nullptr || !image_value->is_string()) image_value = result.find("image");
    if (image_value != nullptr && image_value->is_string()) image = image_value->as_string();
    std::string explicit_image;
    if (options.text("--image", explicit_image) && !explicit_image.empty()) image = explicit_image;
    JsonValue payload = normalize_session(result);
    payload.set("session_id", JsonValue::string(session_id_of(result).empty() ? positional[0] : session_id_of(result)));
    payload.set("image_path", JsonValue::string(png_path(image)));
    write_payload(context, std::move(payload), command, true);
    return 0;
  }
  if (sub == "report") {
    if (positional.empty()) {
      return report_failure(context, command, "monitor report requires a <session> or --file <path>",
                            std::string(), 3, false, true);
    }
    double slow_ms = kDefaultSlowMs;
    double requested = 0.0;
    if (option_number(options, "--slow", requested) && requested >= 0.0) slow_ms = requested;
    JsonValue result;
    const int code = dispatch_tool(context, command,
                                   {{"action", "report", ""},
                                    {"session", positional[0], ""},
                                    {"slow_ms", JsonValue::number(slow_ms).dump_compact(), ""}},
                                   factory, result);
    if (code != 0) return code;
    JsonValue payload = normalize_session(result);
    payload.set("session_id", JsonValue::string(session_id_of(result).empty() ? positional[0] : session_id_of(result)));
    write_payload(context, std::move(payload), command, true);
    return 0;
  }
  JsonValue result;
  const int code = dispatch_tool(context, command, {{"action", "status", ""}}, factory, result);
  if (code != 0) return code;
  write_payload(context, normalize_session(result), command, true);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
