#ifndef GODOT_AUTOPILOT_DEBUG_TOOLS_HPP
#define GODOT_AUTOPILOT_DEBUG_TOOLS_HPP

#include "util/json_value.hpp"
#include <memory>
#include <string>
#include <vector>

#include "tools/domains/debug/debug_ops.hpp"
#include <tools/base/tool_spec.hpp>
#include <tools/base/tool_lifecycle.hpp>

namespace godot_autopilot {
namespace debug_tools {

namespace {

const std::vector<ParamSpec> kPrintDebugLogParams = {
    {"message", "string", "Debug text to record in the plugin log at Info level; the message does not reach the game log", true},
};

const std::vector<ParamSpec> kGetDebugStackParams = {
    {"include_variables", "boolean", "Include variable names in the dump: global_variables per backtrace, local_variables and member_variables per frame (default: false)", false},
};

const std::vector<ParamSpec> kSetDebugPhysicsFpsParams = {
    {"fps", "number", "Physics ticks per second (integer; Godot default is 60, typical debug values 10-60). Applies immediately and globally to the engine but is not persisted — restore 60 when done", true},
};

const std::vector<ParamSpec> kGetDebugInfoParams = {
    {"ids", "array", "Only with action=monitors: array of integer monitor ids to return; each entry includes id, name, type and value. Out-of-range ids return an error", false},
    {"include_custom", "boolean", "Only with action=monitors: when true, return {monitors, custom_names} — the built-in monitor values plus registered custom monitor names", false},
    {"id", "string", "Only with action=custom: name of the custom monitor registered via Performance.add_custom_monitor; returns its value serialized as JSON Variant. Omit id to list registered custom monitor names", false},
};

const std::vector<ParamSpec> kRemoveDebugCustomMonitorParams = {
    {"id", "string", "Name of the custom monitor to remove, as registered via Performance.add_custom_monitor by the game or scripts", true},
};

const std::vector<ParamSpec> kSetDebugVisualsParams = {
    {"enabled", "boolean", "True to show the selected debug visual in editor game runs, false to hide it; the flag is written to project metadata, so it persists in project.godot until changed back", true},
};

const std::vector<std::string> kGetDebugInfoActions = {
    "monitors", "catalog", "custom", "object", "node", "memory"};
const std::vector<std::string> kSetDebugVisualsActions = {
    "collision", "navigation", "performance"};

inline godot_autopilot::util::JsonValue debug_monitors_args(const godot_autopilot::util::JsonValue &args) {
  godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
  const godot_autopilot::util::JsonValue *catalog = args.Find("catalog");
  if (catalog != nullptr && catalog->IsBool() && catalog->GetBool()) {
    out["action"] = godot_autopilot::util::JsonValue("catalog");
    return out;
  }
  const godot_autopilot::util::JsonValue *ids = args.Find("ids");
  if (ids != nullptr) {
    out["action"] = godot_autopilot::util::JsonValue("monitors");
    out["ids"] = *ids;
    return out;
  }
  const godot_autopilot::util::JsonValue *include_custom = args.Find("include_custom");
  if (include_custom != nullptr && include_custom->IsBool() &&
      include_custom->GetBool()) {
    out["action"] = godot_autopilot::util::JsonValue("custom");
    return out;
  }
  out["action"] = godot_autopilot::util::JsonValue("monitors");
  return out;
}

inline godot_autopilot::util::JsonValue project_monitor_value(const godot_autopilot::util::JsonValue &result) {
  godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
  const godot_autopilot::util::JsonValue *inner = result.Find("result");
  if (inner != nullptr && inner->IsArray() && inner->Size() > 0) {
    const godot_autopilot::util::JsonValue *value = (*inner)[0].Find("value");
    if (value != nullptr) {
      out["result"] = *value;
    }
  }
  if (!out.Contains("result")) {
    out["error"] = godot_autopilot::util::JsonValue("monitor value not available");
  }
  return out;
}

inline godot_autopilot::util::JsonValue project_custom_monitor_names(
    const godot_autopilot::util::JsonValue &result) {
  godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
  const godot_autopilot::util::JsonValue *inner = result.Find("result");
  const godot_autopilot::util::JsonValue *names =
      inner != nullptr && inner->IsObject() ? inner->Find("custom_names")
                                            : nullptr;
  if (names != nullptr) {
    out["result"] = *names;
  } else {
    out["error"] = godot_autopilot::util::JsonValue("custom monitor names not available");
  }
  return out;
}

inline godot_autopilot::util::JsonValue visual_args(const godot_autopilot::util::JsonValue &args,
                                  const char *action) {
  godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
  out["action"] = godot_autopilot::util::JsonValue(action);
  const godot_autopilot::util::JsonValue *enabled = args.Find("enabled");
  if (enabled != nullptr) {
    out["enabled"] = *enabled;
  }
  return out;
}

} // namespace

inline std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> make_tools() {
  std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> v;
  v.reserve(6);
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("print_debug_log")
      .desc("Log a debug message through the autopilot log system at Info level. Use it to trace tool flow or mark milestones in an automation run; the message appears in the plugin log, not the game log. Requires 'message' (string); returns result 'ok' on success.")
      .category("Debug")
      .tags({"debug", "print", "log"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kPrintDebugLogParams)
      .handler(debug_ops::handle_print)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("get_debug_stack")
      .desc("Capture script backtraces for all currently running scripts in the editor process. Use it when a script error occurs to see where execution was at capture time; it needs no debug session. Returns per-backtrace language and frame_count, with frames containing function, file and line; include_variables adds global_variables per backtrace plus local_variables and member_variables per frame.")
      .category("Debug")
      .tags({"debug", "stack", "trace"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kGetDebugStackParams)
      .handler(debug_ops::handle_print_stack)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_debug_physics_fps")
      .desc("Set the engine physics ticks per second (physics FPS) globally and immediately. Use it to slow down or speed up physics simulation for debugging; the change is not persisted, so restore 60 after debugging. Requires 'fps' (integer); returns result 'ok' on success.")
      .category("Debug")
      .tags({"debug", "physics", "fps", "set"})
      .side_effect(SideEffect::ModifiesWindow)
      .flags(tool_flags::kNone)
      .params(kSetDebugPhysicsFpsParams)
      .handler(debug_ops::handle_set_physics_fps)
      .build()));
  v.push_back(make_spec_tool(with_aliases(ToolSpec::builder()
      .name("set_debug_visuals")
      .desc("Toggle debug overlays for editor game runs in one tool. action selects the overlay: 'collision' draws collision shapes as wireframes, 'navigation' draws navigation polygons and connections, 'performance' shows the FPS/frame-time overlay. Requires action and enabled (bool); the flag is written to project metadata, so it persists in project.godot until changed back. Returns result 'ok'. Example: {\"action\": \"collision\", \"enabled\": true}.")
      .category("Debug")
      .tags({"debug", "collision", "navigation", "performance", "overlay", "visualize"})
      .side_effect(SideEffect::WritesConfig)
      .flags(tool_flags::kNone)
      .params(kSetDebugVisualsParams)
      .handler(debug_ops::handle_set_visuals)
      .raw_schema(schema::build_action_schema(
          kSetDebugVisualsActions, kSetDebugVisualsParams,
          "collision: collision shape wireframes; navigation: navigation geometry overlays; performance: FPS and frame-time overlay"))
      .aliases({})
      .examples({"set_debug_visuals action=collision enabled=true",
       "set_debug_visuals action=performance enabled=false"})
      .build(),
      {
          ToolAlias{
              "set_debug_collision_visual", "set_debug_visuals",
              [](const godot_autopilot::util::JsonValue &args) {
                return visual_args(args, "collision");
              },
              {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion},
          ToolAlias{
              "set_debug_navigation_visual", "set_debug_visuals",
              [](const godot_autopilot::util::JsonValue &args) {
                return visual_args(args, "navigation");
              },
              {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion},
          ToolAlias{
              "set_debug_performance_visual", "set_debug_visuals",
              [](const godot_autopilot::util::JsonValue &args) {
                return visual_args(args, "performance");
              },
              {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion},
      })));
  v.push_back(make_spec_tool(with_aliases(ToolSpec::builder()
      .name("get_debug_info")
      .desc("Read performance monitor data in one tool. action selects the view: 'monitors' returns the built-in monitor values as {name, type, value} entries for all monitors, or only the given integer ids as {id, name, type, value}; optional include_custom=true returns {monitors, custom_names} with the built-in values plus registered custom monitor names. 'catalog' returns the monitor id table {id, name, type} without values. 'custom' reads one custom monitor by string id and returns its value serialized as JSON Variant; without id it returns the same {monitors, custom_names} view. 'object' returns the object count, 'node' the node count and 'memory' the static memory value, each as a single number. Values are captured at call time. Example: {\"action\": \"object\"} or {\"action\": \"custom\", \"id\": \"enemies_alive\"}.")
      .category("Debug")
      .tags({"debug", "performance", "monitor", "object", "node", "memory", "custom"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kGetDebugInfoParams)
      .handler(debug_ops::handle_get_info)
      .raw_schema(schema::build_action_schema(
          kGetDebugInfoActions, kGetDebugInfoParams,
          "monitors: built-in monitor values (optionally narrowed by ids or include_custom); catalog: monitor id table; custom: one named custom monitor value (names when id is omitted); object: object count; node: node count; memory: static memory"))
      .aliases({})
      .examples({"get_debug_info action=monitors",
       "get_debug_info action=memory",
       "get_debug_info action=custom id=enemies_alive"})
      .build(),
      {
          ToolAlias{
              "get_debug_monitors", "get_debug_info",
              debug_monitors_args, {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion},
          ToolAlias{
              "get_debug_monitor", "get_debug_info",
              [](const godot_autopilot::util::JsonValue &args) {
                godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
                out["action"] = godot_autopilot::util::JsonValue("monitors");
                godot_autopilot::util::JsonValue ids(godot_autopilot::util::JsonValue::array_tag);
                const godot_autopilot::util::JsonValue *monitor = args.Find("monitor");
                if (monitor != nullptr) {
                  ids.PushBack(*monitor);
                }
                out["ids"] = std::move(ids);
                return out;
              },
              project_monitor_value, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion,
              [](const godot_autopilot::util::JsonValue &args) {
                const godot_autopilot::util::JsonValue *monitor = args.Find("monitor");
                if (monitor == nullptr || !monitor->IsNumber()) {
                  godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
                  error["error"] = godot_autopilot::util::JsonValue(
                      "missing required parameter: monitor (integer 0-58)");
                  return error;
                }
                return godot_autopilot::util::JsonValue();
              }},
          ToolAlias{
              "get_debug_monitor_catalog", "get_debug_info",
              [](const godot_autopilot::util::JsonValue &) {
                godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
                out["action"] = godot_autopilot::util::JsonValue("catalog");
                return out;
              },
              {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion},
          ToolAlias{
              "get_debug_object_count", "get_debug_info",
              [](const godot_autopilot::util::JsonValue &) {
                godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
                out["action"] = godot_autopilot::util::JsonValue("object");
                return out;
              },
              {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion},
          ToolAlias{
              "get_debug_memory_usage", "get_debug_info",
              [](const godot_autopilot::util::JsonValue &) {
                godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
                out["action"] = godot_autopilot::util::JsonValue("memory");
                return out;
              },
              {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion},
          ToolAlias{
              "get_debug_node_count", "get_debug_info",
              [](const godot_autopilot::util::JsonValue &) {
                godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
                out["action"] = godot_autopilot::util::JsonValue("node");
                return out;
              },
              {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion},
          ToolAlias{
              "get_debug_custom_monitor_names", "get_debug_info",
              [](const godot_autopilot::util::JsonValue &) {
                godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
                out["action"] = godot_autopilot::util::JsonValue("custom");
                return out;
              },
              project_custom_monitor_names, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion},
          ToolAlias{
              "get_debug_custom_monitor", "get_debug_info",
              [](const godot_autopilot::util::JsonValue &args) {
                godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
                out["action"] = godot_autopilot::util::JsonValue("custom");
                const godot_autopilot::util::JsonValue *id = args.Find("id");
                if (id != nullptr) {
                  out["id"] = *id;
                }
                return out;
              },
              {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion,
              [](const godot_autopilot::util::JsonValue &args) {
                const godot_autopilot::util::JsonValue *id = args.Find("id");
                if (id == nullptr || !id->IsString()) {
                  godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
                  error["error"] =
                      godot_autopilot::util::JsonValue("missing required parameter: id");
                  return error;
                }
                return godot_autopilot::util::JsonValue();
              }},
      })));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("remove_debug_custom_monitor")
      .desc("Remove a custom performance monitor registered via add_custom_monitor by its string id. Use it to clean up monitors no longer needed so they stop consuming per-frame overhead during game runs. Requires 'id' (string) matching the registered name; returns result 'ok' on success. This tool is classified as a destructive side effect because it unregisters and destroys the monitor object that already exists inside the host, and no undo path is provided; confirm=true is required. Example: {\"id\": \"enemies_alive\", \"confirm\": true}.")
      .category("Debug")
      .tags({"debug", "performance", "monitor", "remove", "custom"})
      .side_effect(SideEffect::Destructive)
      .flags(tool_flags::kNone)
      .params(kRemoveDebugCustomMonitorParams)
      .handler(debug_ops::handle_remove_custom_monitor)
      .raw_schema({})
      .aliases({})
      .examples({"{\"id\": \"enemies_alive\", \"confirm\": true}"})
      .build()));
  return v;
}

} // namespace debug_tools
} // namespace godot_autopilot

#endif
