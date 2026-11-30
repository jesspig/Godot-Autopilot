#ifndef GODOT_AUTOPILOT_BATCH_VERDICT_HPP
#define GODOT_AUTOPILOT_BATCH_VERDICT_HPP

#include "tools/base/tool_spec.hpp"

#include "util/json_value.hpp"

#include <cstdint>
#include <string>

namespace godot_autopilot {
namespace batch_detail {

inline bool op_succeeded(const godot_autopilot::util::JsonValue &result) {
  return spec_detail::verdict_of(result).ok;
}

inline void stamp_rollback_skipped(godot_autopilot::util::JsonValue &response,
                                   const std::string &reason) {
  response["rolled_back"] = godot_autopilot::util::JsonValue(int64_t{0});
  if (!reason.empty())
    response["rollback_skipped_reason"] =
        godot_autopilot::util::JsonValue(reason);
}

} // namespace batch_detail
} // namespace godot_autopilot

#endif
