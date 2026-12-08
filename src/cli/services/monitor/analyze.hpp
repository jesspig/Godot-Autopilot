#pragma once

#include <string>
#include <vector>

namespace gda {
namespace cli {
namespace services {
namespace monitor {

struct MonitorDefinition {
  int index = 0;
  std::string name;
  std::string type;
};

struct MonitorFrame {
  int number = 0;
  double delta = 0.0;
  double time = 0.0;
  std::vector<double> builtin;
  std::vector<double> custom;
};

struct SeriesStat {
  std::string name;
  std::string type;
  int samples = 0;
  double min = 0.0;
  double max = 0.0;
  double avg = 0.0;
  double p50 = 0.0;
  double p95 = 0.0;
  double p99 = 0.0;
  double first = 0.0;
  double last = 0.0;
  double delta = 0.0;
};

struct MonitorReport {
  std::string session_id;
  int frames = 0;
  double duration_ms = 0.0;
  double frame_avg_ms = 0.0;
  double frame_p95_ms = 0.0;
  double frame_p99_ms = 0.0;
  double frame_max_ms = 0.0;
  int slow_frames = 0;
  std::vector<SeriesStat> series;
};

bool analyze_monitor_file(const std::string& path, double slow_ms, MonitorReport& out, std::string& error);

}  // namespace monitor
}  // namespace services
}  // namespace cli
}  // namespace gda
