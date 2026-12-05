#ifndef GODOT_AUTOPILOT_RISK_DESCRIPTOR_HPP
#define GODOT_AUTOPILOT_RISK_DESCRIPTOR_HPP

#include <initializer_list>
#include <string>

#include "tools/base/tool_base.hpp"
#include "util/json_value.hpp"

namespace godot_autopilot {
namespace risk {

struct Descriptor {
  SideEffect side_effect = SideEffect::None;
  bool reversible = false;
  std::string target_param;
  std::string scope_param;
  std::string reason;
  std::string recovery;
};

inline std::string first_arg(const godot_autopilot::util::JsonValue &args,
                             std::initializer_list<const char *> keys) {
  if (!args.IsObject()) {
    return std::string();
  }
  for (const char *key : keys) {
    const godot_autopilot::util::JsonValue *value = args.Find(key);
    if (value != nullptr && value->IsString() && !value->GetString().empty()) {
      return value->GetString();
    }
  }
  return std::string();
}

using ScopeEvaluator = godot_autopilot::util::JsonValue (*)(
    const godot_autopilot::util::JsonValue &args);

inline godot_autopilot::util::JsonValue optional_text(const std::string &value) {
  if (value.empty()) {
    return godot_autopilot::util::JsonValue(nullptr);
  }
  return godot_autopilot::util::JsonValue(value);
}

inline godot_autopilot::util::JsonValue os_scope(
    const godot_autopilot::util::JsonValue &args) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  result["target_param"] =
      optional_text(first_arg(args, {"path", "source", "destination", "target"}));
  result["scope_param"] = optional_text(first_arg(args, {"recursive", "scope", "action"}));
  return result;
}

inline godot_autopilot::util::JsonValue scene_scope(
    const godot_autopilot::util::JsonValue &args) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  result["target_param"] =
      optional_text(first_arg(args, {"scene_path", "node_path", "path"}));
  result["scope_param"] = optional_text(first_arg(args, {"recursive", "mode", "target"}));
  return result;
}

inline godot_autopilot::util::JsonValue resource_scope(
    const godot_autopilot::util::JsonValue &args) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  result["target_param"] =
      optional_text(first_arg(args, {"resource_path", "path", "uid"}));
  result["scope_param"] = optional_text(first_arg(args, {"mode", "target"}));
  return result;
}

inline godot_autopilot::util::JsonValue game_scope(
    const godot_autopilot::util::JsonValue &args) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  result["target_param"] =
      optional_text(first_arg(args, {"game_id", "instance_id", "id"}));
  result["scope_param"] = optional_text(first_arg(args, {"action", "scope"}));
  return result;
}

inline ScopeEvaluator evaluator_for(const std::string &tool) {
  if (tool.rfind("os_", 0) == 0) {
    return &os_scope;
  }
  if (tool.rfind("scene_", 0) == 0) {
    return &scene_scope;
  }
  if (tool.rfind("resource_", 0) == 0) {
    return &resource_scope;
  }
  if (tool.rfind("game_", 0) == 0) {
    return &game_scope;
  }
  return nullptr;
}

inline bool known_effect(SideEffect effect) {
  switch (effect) {
    case SideEffect::None:
    case SideEffect::WritesFile:
    case SideEffect::WritesConfig:
    case SideEffect::ShowsAlert:
    case SideEffect::ModifiesWindow:
    case SideEffect::WritesScene:
    case SideEffect::Destructive:
    case SideEffect::Process:
    case SideEffect::CodeExecute:
    case SideEffect::GameRuntime:
      return true;
  }
  return false;
}

inline bool reversible_effect(SideEffect effect) {
  switch (effect) {
    case SideEffect::Destructive:
    case SideEffect::Process:
    case SideEffect::CodeExecute:
    case SideEffect::GameRuntime:
      return false;
    case SideEffect::None:
    case SideEffect::WritesFile:
    case SideEffect::WritesConfig:
    case SideEffect::ShowsAlert:
    case SideEffect::ModifiesWindow:
    case SideEffect::WritesScene:
      return true;
  }
  return false;
}

inline const char *effect_reason(SideEffect effect) {
  switch (effect) {
    case SideEffect::Destructive:
      return "destroys an existing host object with no durable recovery path";
    case SideEffect::Process:
      return "starts or controls an external process";
    case SideEffect::CodeExecute:
      return "executes code supplied through the call";
    case SideEffect::GameRuntime:
      return "drives the running game process";
    case SideEffect::WritesScene:
      return "changes in-memory scene state that feeds later runs and saves";
    case SideEffect::WritesFile:
      return "writes project content that is usually versioned";
    case SideEffect::WritesConfig:
      return "changes editor or project configuration";
    case SideEffect::ShowsAlert:
      return "shows a user-visible alert";
    case SideEffect::ModifiesWindow:
      return "changes editor window state";
    case SideEffect::None:
      return "reads state only";
  }
  return "unknown side effect; failing closed";
}

inline const char *effect_recovery(SideEffect effect) {
  switch (effect) {
    case SideEffect::Destructive:
      return "restore the object from a durable backup or recreate it explicitly";
    case SideEffect::Process:
      return "stop or restart the process and inspect its side effects";
    case SideEffect::CodeExecute:
      return "inspect executed code and repair its external effects manually";
    case SideEffect::GameRuntime:
      return "stop or restart the game and inspect runtime state";
    case SideEffect::WritesScene:
      return "use editor undo or restore the saved scene";
    case SideEffect::WritesFile:
    case SideEffect::WritesConfig:
      return "restore from version control or a saved copy";
    case SideEffect::ShowsAlert:
    case SideEffect::ModifiesWindow:
      return "dismiss the alert or restore the window state";
    case SideEffect::None:
      return "no recovery needed";
  }
  return "do not execute; review the tool declaration first";
}

inline bool fails_closed(const std::string &tool, SideEffect effect) {
  return tool.empty() || !known_effect(effect);
}

inline Descriptor describe(const std::string &tool, SideEffect effect,
                           const godot_autopilot::util::JsonValue &args) {
  Descriptor result;
  result.side_effect = effect;
  result.reversible = reversible_effect(effect) && !fails_closed(tool, effect);
  result.reason = effect_reason(effect);
  result.recovery = effect_recovery(effect);
  if (fails_closed(tool, effect)) {
    result.reason = "unknown tool or side effect; failing closed";
    result.recovery = "do not execute; review the tool declaration first";
    return result;
  }
  const ScopeEvaluator evaluator = evaluator_for(tool);
  if (evaluator == nullptr) {
    result.reason = std::string(effect_reason(effect)) + "; declared from ToolSpec metadata";
    return result;
  }
  const godot_autopilot::util::JsonValue scope = evaluator(args);
  const godot_autopilot::util::JsonValue *target = scope.Find("target_param");
  const godot_autopilot::util::JsonValue *breadth = scope.Find("scope_param");
  if (target != nullptr && target->IsString()) {
    result.target_param = target->GetString();
  }
  if (breadth != nullptr && breadth->IsString()) {
    result.scope_param = breadth->GetString();
  }
  if (result.target_param.empty()) {
    result.reason = std::string(effect_reason(effect)) + "; target could not be evaluated";
  }
  return result;
}

inline godot_autopilot::util::JsonValue to_json(const Descriptor &descriptor) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  result["side_effect"] = godot_autopilot::util::JsonValue(side_effect_name(descriptor.side_effect));
  result["reversible"] = godot_autopilot::util::JsonValue(descriptor.reversible);
  result["target_param"] = optional_text(descriptor.target_param);
  result["scope_param"] = optional_text(descriptor.scope_param);
  result["reason"] = godot_autopilot::util::JsonValue(descriptor.reason);
  result["recovery"] = godot_autopilot::util::JsonValue(descriptor.recovery);
  return result;
}

inline godot_autopilot::util::JsonValue ack_required(
    const std::string &tool, SideEffect effect,
    const godot_autopilot::util::JsonValue &args) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  result["code"] = godot_autopilot::util::JsonValue("risk_ack_required");
  result["error"] =
      godot_autopilot::util::JsonValue("risk acknowledgement required before calling '" +
                                       tool + "'");
  result["confirm_required"] = godot_autopilot::util::JsonValue(true);
  result["side_effect"] = godot_autopilot::util::JsonValue(side_effect_name(effect));
  result["risk"] = to_json(describe(tool, effect, args));
  result["ack"] = godot_autopilot::util::JsonValue(
      "review the six risk fields, then retry with arguments.confirm=true");
  return result;
}

} // namespace risk
} // namespace godot_autopilot

#endif
