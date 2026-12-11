#ifndef GODOT_AUTOPILOT_REIMPORT_FLOW_HPP
#define GODOT_AUTOPILOT_REIMPORT_FLOW_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace godot_autopilot {
namespace resource_ops_detail {

inline std::string reimport_sidecar_path(const std::string &path) {
  return path + ".import";
}

struct ReimportScanPlan {
  bool needs_scan = false;
  std::size_t without_sidecar = 0;
  std::size_t total = 0;
};

inline ReimportScanPlan plan_reimport_scan(const std::vector<std::string> &paths,
                                           bool (*sidecar_exists)(const std::string &)) {
  ReimportScanPlan plan;
  plan.total = paths.size();
  for (const std::string &path : paths) {
    if (!sidecar_exists(reimport_sidecar_path(path))) plan.without_sidecar += 1;
  }
  plan.needs_scan = plan.without_sidecar > 0;
  return plan;
}

inline bool import_state_is_terminal(const std::string &state) {
  return state == "imported" || state == "missing";
}

inline bool import_wait_should_continue(const std::string &state, int64_t elapsed_ms,
                                        int64_t timeout_ms) {
  if (import_state_is_terminal(state)) return false;
  return elapsed_ms < timeout_ms;
}

constexpr int64_t kDefaultImportWaitMs = 3000;
constexpr int64_t kMaxImportWaitMs = 10000;

inline int64_t clamp_import_wait_ms(int64_t requested_ms) {
  if (requested_ms < 0) return 0;
  if (requested_ms > kMaxImportWaitMs) return kMaxImportWaitMs;
  return requested_ms;
}

} // namespace resource_ops_detail
} // namespace godot_autopilot

#endif
