#ifndef GODOT_AUTOPILOT_TOOL_CONFIRMATION_HPP
#define GODOT_AUTOPILOT_TOOL_CONFIRMATION_HPP

#include <string>

#include "tools/base/risk_descriptor.hpp"
#include "tools/base/tool_base.hpp"
#include "util/json_value.hpp"

namespace godot_autopilot {
namespace confirmation {

inline bool required_for(SideEffect effect) {
  switch (effect) {
    case SideEffect::Destructive:
    case SideEffect::Process:
    case SideEffect::CodeExecute:
    case SideEffect::GameRuntime:
      return true;
    case SideEffect::None:
    case SideEffect::WritesFile:
    case SideEffect::WritesConfig:
    case SideEffect::ShowsAlert:
    case SideEffect::ModifiesWindow:
    case SideEffect::WritesScene:
      return false;
  }
  return true;
}

inline bool provided(const godot_autopilot::util::JsonValue &args) {
  if (!args.IsObject()) {
    return false;
  }
  const godot_autopilot::util::JsonValue *value = args.Find("confirm");
  return value != nullptr && value->IsBool() && value->GetBool();
}

inline bool required(const std::string &tool, SideEffect effect,
                     const godot_autopilot::util::JsonValue &args) {
  return !provided(args) &&
         (required_for(effect) || risk::fails_closed(tool, effect));
}

inline godot_autopilot::util::JsonValue risk_ack(
    const std::string &tool, SideEffect effect,
    const godot_autopilot::util::JsonValue &args) {
  return risk::ack_required(tool, effect, args);
}

} // namespace confirmation
} // namespace godot_autopilot

#endif
