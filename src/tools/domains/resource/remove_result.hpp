#ifndef GODOT_AUTOPILOT_REMOVE_RESULT_HPP
#define GODOT_AUTOPILOT_REMOVE_RESULT_HPP

#include "util/json_value.hpp"

#include <cstdint>
#include <string>
#include <utility>

namespace godot_autopilot {
namespace resource_ops_detail {

enum class RemoveDisposition { kTrashed, kTrashUnavailable };

inline bool disposition_deletes(RemoveDisposition disposition) {
  return disposition == RemoveDisposition::kTrashed;
}

inline RemoveDisposition classify_remove_disposition(bool os_available, bool trash_ok) {
  if (!os_available || !trash_ok)
    return RemoveDisposition::kTrashUnavailable;
  return RemoveDisposition::kTrashed;
}

inline godot_autopilot::util::JsonValue trash_unavailable_error(
    const std::string &path, int64_t dependent_count,
    int64_t engine_error_code = -1) {
  using JV = godot_autopilot::util::JsonValue;
  JV error(JV::object_tag);
  error["error"] =
      JV("trash_unavailable: OS trash refused " + path + "; nothing was deleted");
  error["code"] = JV("trash_unavailable");
  error["engine_error_code"] = JV(engine_error_code);
  error["retryable"] = JV(false);
  JV details(JV::object_tag);
  details["code"] = JV("trash_unavailable");
  details["path"] = JV(path);
  details["dependent_count"] = JV(dependent_count);
  details["engine_error_code"] = JV(engine_error_code);
  details["trashed"] = JV(false);
  details["permanent"] = JV(false);
  error["structured_error"] = std::move(details);
  return error;
}

inline void stamp_remove_result(godot_autopilot::util::JsonValue &result,
                                RemoveDisposition disposition) {
  using JV = godot_autopilot::util::JsonValue;
  result["trashed"] = JV(disposition == RemoveDisposition::kTrashed);
  result["permanent"] = JV(false);
}

inline void stamp_dependents(godot_autopilot::util::JsonValue &result,
                             godot_autopilot::util::JsonValue dependents,
                             int64_t dependent_count) {
  result["dependents"] = std::move(dependents);
  result["dependent_count"] = godot_autopilot::util::JsonValue(dependent_count);
}

} // namespace resource_ops_detail
} // namespace godot_autopilot

#endif
