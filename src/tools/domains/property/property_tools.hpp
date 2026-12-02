#ifndef GODOT_AUTOPILOT_PROPERTY_TOOLS_HPP
#define GODOT_AUTOPILOT_PROPERTY_TOOLS_HPP

#include "util/json_value.hpp"
#include <memory>
#include <string>
#include <vector>

#include "tools/domains/property/property_ops.hpp"
#include <tools/base/tool_spec.hpp>
#include <tools/base/tool_lifecycle.hpp>

namespace godot_autopilot {
namespace property_tools {

namespace {

const std::vector<ParamSpec> kPropertyGetParams = {
    {"path", "string", "Node path in the edited scene (string, e.g. 'Player' or 'Player/Camera2D')", true},
    {"property", "string", "Property name to read (string, e.g. 'position', 'visible')", true},
};

const std::vector<ParamSpec> kPropertySetParams = {
    {"path", "string", "Node path (scene-relative or absolute). memory:// is a resource namespace and is NOT valid here — memory resources go in the value parameter (e.g. {\"resource\": \"memory://name\"}). The response includes scene_path and scene_unsaved so the caller can confirm which scene was written", true},
    {"property", "string", "Single property name to set, dot-separated paths allowed (e.g. 'position', 'material.albedo_color'). Mutually exclusive with 'properties'; required in single form", false},
    {"value", "json", "Single property value. Resource references use two forms: {\"path\": \"res://xxx.tres\"} or {\"resource\": \"memory://name\"} (memory rejected on nodes). Dictionary properties take a JSON object; SpriteFrames 'animations' accepts an array or an object mapping names to {frames, speed, loop}. Required in single form", false},
    {"properties", "object", "Batch map of property names to values applied in one call (e.g. {\"position\": {\"x\": 1, \"y\": 2}, \"visible\": false}). Object-typed entries run first, then the rest, mirroring create_scene_node; mutually exclusive with property/value; max 32 entries", false},
    {"atomic", "boolean", "Batch form only: when true (default for the batch alias) the batch is all-or-nothing; when false best-effort partial success is returned with applied_properties plus failed entries", false},
    {"type_hint", "string", "Variant type hint for single form only (e.g. Vector2, Color, int, float). Omit to infer from metadata; must not be used with 'properties'", false},
};

const std::vector<ParamSpec> kSetNodeTransformParams = {
    {"path", "string", "Node path in the edited scene (string, e.g. 'Player' or 'Player/Camera2D')", true},
    {"space", "string", "Transform space: 'local' (default) writes the values directly to position/rotation/scale; 'global' interprets them in world space and converts to local via the parent global transform", false},
    {"position", "object", "Target position as an object with numeric fields: {x, y} for 2D nodes (Node2D, Control), {x, y, z} for Node3D", false},
    {"rotation", "number", "Rotation in radians: a number for 2D nodes (or {radians: n}); an euler object {x, y, z} for Node3D. Degrees are rejected — convert with radians = degrees * 3.1415926535 / 180", false},
    {"scale", "object", "Target scale as an object with numeric fields: {x, y} for 2D nodes, {x, y, z} for Node3D", false},
};

const std::vector<ParamSpec> kPropertyGetListParams = {
    {"path", "string", "Node path in the edited scene (string, e.g. 'Player')", true},
    {"only_script_variables", "boolean", "Only return properties with PROPERTY_USAGE_SCRIPT_VARIABLE (usage bit 4096), i.e. script-declared variables (default: false)", false},
    {"property_filter", "string", "Case-sensitive substring filter on property names (default: empty = no filter)", false},
};

const std::vector<ParamSpec> kSignalConnectParams = {
    {"source_path", "string", "Node path of the signal emitter (string, e.g. 'Player')", true},
    {"signal", "string", "Signal name on the source node (string, e.g. 'health_changed')", true},
    {"target_path", "string", "Node path of the receiver (string, e.g. 'UI/HealthBar')", true},
    {"method", "string", "Method name to call on the target node (string, e.g. 'set_health')", true},
    {"persist", "boolean", "Persist the connection with CONNECT_PERSIST so it is saved with the scene and inherited by instantiations (boolean, default: true); false creates a runtime-only connection that is not saved", false},
};

const std::vector<ParamSpec> kSignalDisconnectParams = {
    {"source_path", "string", "Node path of the signal emitter (string, e.g. 'Player')", true},
    {"signal", "string", "Signal name on the source node (string, e.g. 'health_changed')", true},
    {"target_path", "string", "Node path of the receiver (string, e.g. 'UI/HealthBar')", true},
    {"method", "string", "Method name of the connected callable (string, e.g. 'set_health')", true},
};

inline godot_autopilot::util::JsonValue set_properties_batch_args(
    const godot_autopilot::util::JsonValue &args) {
  godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
  const godot_autopilot::util::JsonValue *path = args.Find("path");
  const godot_autopilot::util::JsonValue *properties = args.Find("properties");
  if (path != nullptr) out["path"] = *path;
  if (properties != nullptr) out["properties"] = *properties;
  const godot_autopilot::util::JsonValue *atomic = args.Find("atomic");
  out["atomic"] = atomic != nullptr ? *atomic : godot_autopilot::util::JsonValue(true);
  return out;
}

inline godot_autopilot::util::JsonValue validate_set_properties_batch(
    const godot_autopilot::util::JsonValue &args) {
  const godot_autopilot::util::JsonValue *path = args.Find("path");
  const godot_autopilot::util::JsonValue *properties = args.Find("properties");
  const godot_autopilot::util::JsonValue *atomic = args.Find("atomic");
  if (path == nullptr || !path->IsString()) {
    godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
    error["error"] = godot_autopilot::util::JsonValue("missing required parameter: path");
    return error;
  }
  if (properties == nullptr || !properties->IsObject()) {
    godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
    error["error"] = godot_autopilot::util::JsonValue("missing required parameter: properties");
    return error;
  }
  if (atomic != nullptr && !atomic->IsBool()) {
    godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
    error["error"] = godot_autopilot::util::JsonValue("invalid parameter: atomic must be a boolean");
    return error;
  }
  return godot_autopilot::util::JsonValue();
}

} // namespace

inline ToolSpec make_set_node_transform_spec();

inline std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> make_tools() {
  std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> v;
  v.reserve(6);
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("property_get")
      .desc("Read a single property value from a scene node. Requires 'path' and 'property'; errors with candidate suggestions when the node or property does not exist (use property_get_list to see valid names). Returns the exact serialized value — unlike get_scene_tree's include_properties summary, which returns up to 20 filtered properties in one snapshot. Optional 'properties' (array of 1-32 non-empty names, mutually exclusive with 'property') reads many properties in one round trip and returns {name: value} plus 'missing' for absent names instead of failing the batch. Properties starting with 'metadata/' read node metadata via has_meta/get_meta and report absent keys in 'missing' (single reads report 'meta not found').")
      .category("Properties")
      .tags({"property", "get"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kPropertyGetParams)
      .handler(property_ops::handle_get)
      .build()));
  v.push_back(make_spec_tool(with_aliases(ToolSpec::builder()
      .name("property_set")
      .desc("Set properties on a scene node. Color values must be objects {r, g, b, a} with 0-1 components (a optional), e.g. {\"r\":1.0,\"g\":0.5,\"b\":0.5,\"a\":1.0}, not [r,g,b,a] arrays. Single form requires 'path', 'property' and 'value'; batch form passes 'properties' as an object map instead (mutually exclusive, max 32, object-typed entries first then the rest, mirroring create_scene_node). Batch form accepts optional 'atomic' to select all-or-nothing rollback versus best-effort partial success. Property names accept dot paths (a.b.c) into sub-resources with full-path errors and candidates. Omit 'type_hint' to infer the Variant type from metadata (single form only). Resource values resolve via {\"path\": \"res://...\"}; object-typed properties accept inline {\"type\": \"RectangleShape2D\", \"properties\": {...}} (nesting limit 4, echoed in 'inline_resources'). Dictionary properties take JSON objects; SpriteFrames 'animations' accepts an engine array or a dict mapping names to {frames, speed, loop} assembled into the engine array form. memory:// rejected on nodes. Returns 'ok' with undo info and editor undo registration (undoable:false for object values). Script global-class typed arrays validate each element by script identity and build script-typed arrays (failures carry 'element_script_loaded'). Properties starting with 'metadata/' address node metadata: keys must be non-empty without spaces, :, (), [], / or .., values are stored directly from JSON without type checks via set_meta with editor undo (set_meta/remove_meta) and echo 'meta_old'/'meta_new'.")
      .category("Properties")
      .tags({"property", "set"})
      .side_effect(SideEffect::WritesScene)
      .flags(tool_flags::kNone | tool_flags::kSceneTarget)
      .params(kPropertySetParams)
      .handler(property_ops::handle_set)
      .build(),
      {
          ToolAlias{
              "set_properties_batch", "property_set",
              set_properties_batch_args, {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion,
              validate_set_properties_batch},
      })));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("property_get_list")
      .desc("List every property of a scene node with its metadata. Requires 'path'; returns an array of entries with name, type (Variant type name and id), hint (property hint name), hint_string, usage flags and class_name. Use it to discover valid property names and enum ordering before property_get or property_set.")
      .category("Properties")
      .tags({"property", "list"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kPropertyGetListParams)
      .handler(property_ops::handle_get_list)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("signal_connect")
      .desc("Connect a signal on 'source_path' to a method on 'target_path'; requires 'source_path', 'signal', 'target_path', 'method'. 'persist' (default true) uses CONNECT_PERSIST, saving the connection with the scene and making every instantiation inherit it; set false for a runtime-only connection that is not saved. Returns 'connected', or 'already_connected' when the pair already exists (use signal_disconnect to remove it), plus 'persisted' and a note.")
      .category("Properties")
      .tags({"signal", "connect"})
      .side_effect(SideEffect::WritesScene)
      .flags(tool_flags::kNone)
      .params(kSignalConnectParams)
      .handler(property_ops::handle_signal_connect)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("signal_disconnect")
      .desc("Remove a signal connection previously created by signal_connect. Requires the same four parameters: 'source_path', 'signal', 'target_path', 'method'. Returns 'disconnected', or 'not_connected' when the signal+callable pair does not exist (idempotent — repeated calls are safe). Persistent connections removed here stop being saved with the scene.")
      .category("Properties")
      .tags({"signal", "disconnect"})
      .side_effect(SideEffect::WritesScene)
      .flags(tool_flags::kNone)
      .params(kSignalDisconnectParams)
      .handler(property_ops::handle_signal_disconnect)
      .build()));
  v.push_back(make_spec_tool(make_set_node_transform_spec()));
  return v;
}

inline ToolSpec make_set_node_transform_spec() {
  return ToolSpec::builder()
      .name("set_node_transform")
      .desc("Set the transform of a scene node in a single undo step. Requires 'path' plus at least one of 'position', 'rotation', 'scale'. 2D nodes (Node2D, Control) take position as {x, y}, rotation as a radians number (or {radians: n}) and scale as {x, y}; Node3D takes position as {x, y, z}, rotation as euler angles {x, y, z} in radians and scale as {x, y, z}. Rotation is always radians: a 'degrees' field is rejected with the conversion formula. 'space' selects 'local' (default, values written directly) or 'global' (values interpreted in world space and converted to local via the parent global transform). Values flow through the same strict conversion and readback chain as set_properties_batch with one shared editor undo action. Returns applied_properties, space, failed (empty on success), property_warnings only when the engine adjusted a value, undo entries plus scene_path and scene_unsaved.")
      .category("Properties")
      .tags({"property", "transform"})
      .side_effect(SideEffect::WritesScene)
      .flags(tool_flags::kSceneTarget)
      .params(kSetNodeTransformParams)
      .handler(property_ops::handle_set_transform)
      .build();
}

} // namespace property_tools
} // namespace godot_autopilot

#endif