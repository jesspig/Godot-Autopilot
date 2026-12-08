#include "app/commands/monitor.hpp"

#include <cmath>
#include <cstdlib>
#include <string>

#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "services/monitor/analyze.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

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

}  // namespace

int monitor_report_file(const CommandContext& context, const std::string& file) {
  const spec::OptionsView& options = *context.options;
  double slow_ms = 33.3;
  std::string slow_text;
  if (options.text("--slow", slow_text) && !slow_text.empty()) {
    char* end = nullptr;
    const double parsed = std::strtod(slow_text.c_str(), &end);
    if (end != nullptr && *end == '\0' && std::isfinite(parsed) && parsed >= 0.0) slow_ms = parsed;
  }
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

}  // namespace app
}  // namespace cli
}  // namespace gda
