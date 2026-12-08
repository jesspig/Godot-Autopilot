#include "services/monitor/analyze.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"

namespace gda {
namespace cli {
namespace services {
namespace monitor {
namespace {

using gda::cli::model::JsonValue;

bool parse_document(const std::string& text, JsonValue& out) {
  std::string error;
  return gda::cli::model::parse_json(text, out, error);
}

std::vector<MonitorDefinition> read_definitions(const JsonValue* value) {
  std::vector<MonitorDefinition> out;
  if (value == nullptr || !value->is_array()) return out;
  for (const JsonValue& item : value->items()) {
    if (!item.is_object()) continue;
    MonitorDefinition definition;
    const JsonValue* index = item.find("i");
    if (index != nullptr && index->is_number()) definition.index = static_cast<int>(index->as_number());
    const JsonValue* name = item.find("n");
    if (name != nullptr && name->is_string()) definition.name = name->as_string();
    const JsonValue* type = item.find("t");
    if (type != nullptr && type->is_string()) definition.type = type->as_string();
    if (definition.name.empty()) continue;
    out.push_back(std::move(definition));
  }
  return out;
}

std::vector<double> read_samples(const JsonValue* value) {
  std::vector<double> out;
  if (value == nullptr || !value->is_array()) return out;
  for (const JsonValue& item : value->items()) {
    out.push_back(item.is_number() ? item.as_number() : 0.0);
  }
  return out;
}

double at(const std::vector<double>& values, std::size_t index) {
  return index < values.size() ? values[index] : 0.0;
}

double percentile(const std::vector<double>& sorted, double fraction) {
  if (sorted.empty()) return 0.0;
  const double raw = std::ceil(fraction * static_cast<double>(sorted.size())) - 1.0;
  const double clamped = std::min(static_cast<double>(sorted.size()) - 1.0, std::max(0.0, raw));
  return sorted[static_cast<std::size_t>(clamped)];
}

SeriesStat compute_stat(const std::string& name, const std::string& type, const std::vector<double>& source) {
  SeriesStat stat;
  stat.name = name;
  stat.type = type;
  std::vector<double> sorted;
  for (const double value : source) {
    if (std::isfinite(value)) sorted.push_back(value);
  }
  if (sorted.empty()) return stat;
  std::sort(sorted.begin(), sorted.end());
  double sum = 0.0;
  for (const double value : sorted) sum += value;
  stat.samples = static_cast<int>(sorted.size());
  stat.min = sorted.front();
  stat.max = sorted.back();
  stat.avg = sum / static_cast<double>(sorted.size());
  stat.p50 = percentile(sorted, 0.5);
  stat.p95 = percentile(sorted, 0.95);
  stat.p99 = percentile(sorted, 0.99);
  for (const double value : source) {
    if (!std::isfinite(value)) continue;
    stat.first = value;
    break;
  }
  for (std::size_t index = source.size(); index > 0; --index) {
    const double value = source[index - 1];
    if (!std::isfinite(value)) continue;
    stat.last = value;
    break;
  }
  stat.delta = stat.last - stat.first;
  return stat;
}

}  // namespace

bool analyze_monitor_file(const std::string& path, double slow_ms, MonitorReport& out, std::string& error) {
  std::string text;
  if (!gda::cli::platform::fs_read_file(path, text, error)) return false;
  std::vector<MonitorFrame> frames;
  std::vector<MonitorDefinition> builtin;
  std::vector<MonitorDefinition> custom;
  std::string session_id;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t end = text.find('\n', start);
    std::string line = end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (end == std::string::npos) start = text.size() + 1;
    else start = end + 1;
    bool blank = true;
    for (const char ch : line) {
      if (ch != ' ' && ch != '\t') {
        blank = false;
        break;
      }
    }
    if (blank) continue;
    JsonValue record;
    if (!parse_document(line, record) || !record.is_object()) continue;
    const JsonValue* type = record.find("type");
    if (type == nullptr || !type->is_string()) continue;
    const std::string kind = type->as_string();
    if (kind == "session") {
      const JsonValue* id = record.find("id");
      if (id != nullptr && id->is_string()) session_id = id->as_string();
      builtin = read_definitions(record.find("builtin_monitors"));
      custom = read_definitions(record.find("custom_monitors"));
      continue;
    }
    if (kind == "custom_change") {
      custom = read_definitions(record.find("custom_monitors"));
      continue;
    }
    if (kind != "frame") continue;
    MonitorFrame frame;
    const JsonValue* number = record.find("n");
    if (number != nullptr && number->is_number()) frame.number = static_cast<int>(number->as_number());
    const JsonValue* delta = record.find("d");
    if (delta != nullptr && delta->is_number()) frame.delta = delta->as_number();
    const JsonValue* time = record.find("t");
    if (time != nullptr && time->is_number()) frame.time = time->as_number();
    frame.builtin = read_samples(record.find("v"));
    frame.custom = read_samples(record.find("c"));
    frames.push_back(std::move(frame));
  }

  std::vector<double> deltas;
  deltas.reserve(frames.size());
  for (const MonitorFrame& frame : frames) deltas.push_back(frame.delta);
  const SeriesStat frame_stat = compute_stat("frame/delta_ms", "time", deltas);

  out = MonitorReport();
  out.session_id = session_id;
  out.frames = static_cast<int>(frames.size());
  out.frame_avg_ms = frame_stat.avg;
  out.frame_p95_ms = frame_stat.p95;
  out.frame_p99_ms = frame_stat.p99;
  out.frame_max_ms = frame_stat.max;
  if (!frames.empty()) {
    const double duration = frames.back().time - frames.front().time;
    out.duration_ms = duration > 0.0 ? duration : 0.0;
  }
  for (const MonitorFrame& frame : frames) {
    if (frame.delta > slow_ms) ++out.slow_frames;
  }
  for (std::size_t index = 0; index < builtin.size(); ++index) {
    std::vector<double> values;
    values.reserve(frames.size());
    for (const MonitorFrame& frame : frames) values.push_back(at(frame.builtin, index));
    out.series.push_back(compute_stat(builtin[index].name, builtin[index].type, values));
  }
  for (std::size_t index = 0; index < custom.size(); ++index) {
    std::vector<double> values;
    values.reserve(frames.size());
    for (const MonitorFrame& frame : frames) values.push_back(at(frame.custom, index));
    out.series.push_back(compute_stat(custom[index].name, custom[index].type, values));
  }
  return true;
}

}  // namespace monitor
}  // namespace services
}  // namespace cli
}  // namespace gda
