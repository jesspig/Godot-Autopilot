#ifndef GODOT_AUTOPILOT_SCRIPT_TOOLS_HPP
#define GODOT_AUTOPILOT_SCRIPT_TOOLS_HPP

#include "util/json_value.hpp"
#include <memory>
#include <string>
#include <vector>

#include "tools/domains/script/script_ops.hpp"
#include "tools/domains/script/script_patch_ops.hpp"
#include <tools/base/tool_spec.hpp>

namespace godot_autopilot {
namespace script_tools {

namespace {

const std::vector<ParamSpec> kExecuteScriptParams = {
    {"expression", "string", "GDScript expression or code to execute; a single expression auto-returns its value. Pass exactly one of expression or source_code (aliases — providing both is rejected)", false},
    {"source_code", "string", "Alias of expression: GDScript code to execute in the editor process; a single expression auto-returns its value. Pass exactly one of expression or source_code (aliases — providing both is rejected)", false},
};

const std::vector<ParamSpec> kCreateScriptParams = {
    {"path", "string", "Script file path to create (e.g. res://scripts/enemy.gd)", true},
    {"source_code", "string", "GDScript source code; compiled before saving, compilation errors abort the call", false},
    {"overwrite", "boolean", "Overwrite an existing file (default: false); false errors when the file already exists", false},
};

const std::vector<ParamSpec> kPatchScriptParams = {
    {"path", "string", "Script file path to patch (e.g. res://player.gd); the file must already exist — patch_script never creates files, use create_script for new files", true},
    {"anchor", "string", "Non-empty literal text located in the current file; only the first occurrence is modified and the total count is reported as anchor_occurrences — a missing anchor fails with zero disk writes", true},
    {"replacement", "string", "New text; in replace mode it swaps the first anchor occurrence, in insert mode it is inserted right after it; empty string deletes the anchor in replace mode", true},
    {"mode", "string", "Patch mode: 'replace' (default, swap the first anchor occurrence) or 'insert' (insert after the first anchor occurrence)", false},
    {"preview", "boolean", "Return a diff preview with before_context and after_context without writing or compiling (default: false); either preview or dry_run enables preview-only mode", false},
    {"dry_run", "boolean", "Alias of preview: validate and preview without writing (default: false)", false},
};

const std::vector<ParamSpec> kAttachScriptToNodeParams = {
    {"node_path", "string", "Node path in the edited scene to attach the script to. The response includes scene_path and scene_unsaved to confirm which scene was written", true},
    {"script_path", "string", "Resource path of a Script resource (e.g. a .gd file or another Script); the resource must be a Script", true},
};

const std::vector<ParamSpec> kDetachScriptFromNodeParams = {
    {"node_path", "string", "Node path in the edited scene to detach the script from", true},
};

const std::vector<ParamSpec> kGetScriptPropertyParams = {
    {"script_path", "string", "Resource path of the script (.gd file) to read a declared default property from; exactly one of script_path or node_path is required", false},
    {"node_path", "string", "Node path to read the current property value from; exactly one of script_path or node_path is required", false},
    {"property", "string", "Property name", true},
};

const std::vector<ParamSpec> kSetScriptPropertyParams = {
    {"node_path", "string", "Node path in the edited scene", true},
    {"property", "string", "Property name", true},
    {"value", "json", "Property value as JSON; the tool performs no type or read-only validation and creates no undo entry — use property_set for validated, undoable changes", true},
};

const std::vector<ParamSpec> kCallScriptNodeParams = {
    {"node_path", "string", "Node path in the edited scene", true},
    {"function", "string", "Method name to call; the node's script must be @tool to run in the editor", true},
    {"args", "array", "Function arguments (serialized as Variants)", false},
};

const std::vector<ParamSpec> kReloadScriptParams = {
    {"path", "string", "Script file path (e.g. res://player.gd)", true},
    {"keep_state", "boolean", "Passed to the final reload(true/false): when the script has live instances (a node already uses it) keep_state must be true, otherwise Godot returns ERR_ALREADY_IN_USE (22); default false", false},
};

const std::vector<ParamSpec> kGetScriptPropertyListParams = {
    {"path", "string", "Script file path (e.g. res://player.gd)", true},
};

} // namespace

inline std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> make_tools() {
  std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> v;
  v.reserve(10);
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("execute_script")
      .desc("Execute arbitrary GDScript synchronously in the editor process. Pass the code as either expression or source_code — they are aliases, pass exactly one; providing both is rejected with invalid parameter, and providing neither reports missing required parameter: expression or source_code. Single-expression input returns its value automatically, while multi-line code needs an explicit return statement; this auto-return is editor-side only — execute_game_script never auto-returns a single bare expression and needs an explicit return for a value. print() output appears in the output field, errors in the errors field. Compilation errors include line mapping and the wrapped source. There is no timeout — long code blocks the editor. The environment exposes SceneRoot (edited scene root) for node access; for the running game process use execute_game_script instead.")
      .category("Scripts")
      .tags({"script", "execute", "gdscript"})
      .side_effect(SideEffect::CodeExecute)
      .flags(tool_flags::kNone)
      .params(kExecuteScriptParams)
      .handler(script_ops::handle_execute_gdscript)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_script")
      .desc("Create a new GDScript file and save it to disk. Requires path and source_code; source_code is written as UTF-8, so non-ASCII (e.g. CJK) content round-trips byte-exact. The script is compiled before saving and compilation errors abort the call with parser output. overwrite defaults to false — an existing file errors unless overwrite=true. Returns path, class and overwritten; cache_refreshed reports whether the freshly written file was re-read into the resource cache (cache_refresh_error is included when that reload failed); global_class_name is included when the script declares one. The file content is read back from disk after saving and verified against source_code (see verified/readback/disk_bytes/content_hash fields — disk_bytes is the read-back byte length and content_hash is the FNV-1a-64 hex of the bytes actually read from disk, with content_hash_algo naming the algorithm, so a successful response is self-proving without a follow-up read); locked-file write failures surface as verified=false instead of silent success. Do not issue create_script calls for the same file in parallel requests — serial writes to the same path are not synchronized. After changing a script that the running game uses, call reload_game_scripts first and then reload_current_scene (or retry the operation) — reloading the scene alone does not guarantee the on-disk version is re-read (CACHE_MODE_REUSE).")
      .category("Scripts")
      .tags({"script", "create"})
      .side_effect(SideEffect::WritesFile)
      .flags(tool_flags::kNone)
      .params(kCreateScriptParams)
      .handler(script_ops::handle_create)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("patch_script")
      .desc("Patch one anchored spot in an existing GDScript file, coexisting with create_script (which writes whole files). Requires path, anchor (non-empty literal text located in the current file) and replacement (new text; empty string deletes the anchor in replace mode). Optional mode (default 'replace'): 'replace' swaps the first anchor occurrence for replacement, 'insert' inserts replacement right after the first anchor occurrence; further occurrences are left untouched and reported via anchor_occurrences. A missing anchor fails explicitly with zero disk writes. Optional preview/dry_run (default false; either true) returns a diff preview (before_context/after_context plus byte counts) without writing or compiling. The formal write compiles the patched text first via the same gate as create_script and aborts with zero disk writes on compilation failure; save/readback failures restore the original content best-effort (see rolled_back/rollback_error) and surface as verified=false with write_issue instead of silent success. Success responses mirror create_script self-proof fields (verified/readback/disk_bytes/content_hash/content_hash_algo, all derived from the disk readback). Do not issue patch_script/create_script calls for the same file in parallel requests — serial writes to the same path are not synchronized. After patching a script that the running game uses, call reload_game_scripts first and then reload_current_scene (or retry the operation) — reloading the scene alone does not guarantee the on-disk version is re-read (CACHE_MODE_REUSE).")
      .category("Scripts")
      .tags({"script", "patch", "edit"})
      .side_effect(SideEffect::WritesFile)
      .flags(tool_flags::kNone)
      .params(kPatchScriptParams)
      .handler(script_patch_ops::handle_patch)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("attach_script_to_node")
      .desc("Attach a Script resource (e.g. a .gd file or another Script) to a node in the edited scene, registered with the editor undo/redo. Requires node_path and script_path. The script is always re-read from disk (CACHE_MODE_IGNORE) before attaching, so a node never receives a stale cached instance after the file changed outside the editor. Returns 'script attached to <path>' plus instantiated. When the script lacks @tool it cannot be instantiated in the editor, so its methods only run once the game runs — call_script_node reports the same restriction. Replacing an existing script does not migrate exported references (node_paths may be left dangling) — rewire them after attaching.")
      .category("Scripts")
      .tags({"script", "attach", "node"})
      .side_effect(SideEffect::WritesScene)
      .flags(tool_flags::kNone | tool_flags::kSceneTarget)
      .params(kAttachScriptToNodeParams)
      .handler(script_ops::handle_attach_to_node)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("detach_script_from_node")
      .desc("Remove the script from a node in the edited scene, registered with the editor undo/redo. Requires node_path. Returns 'script detached from <path>'. The node keeps its other properties; attach a new script later with attach_script_to_node. Use it before re-attaching an updated script during iteration.")
      .category("Scripts")
      .tags({"script", "detach", "node"})
      .side_effect(SideEffect::WritesScene)
      .flags(tool_flags::kNone)
      .params(kDetachScriptFromNodeParams)
      .handler(script_ops::handle_detach_from_node)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("get_script_property")
      .desc("Read a property value from either a script or a scene node. With script_path it returns the script's declared default value for the property; with node_path it reads the node's current property value. Provide exactly one of the two. Optional fresh (default false, script_path only) re-reads the .gd file from disk with CACHE_MODE_IGNORE so a freshly written file is observed instead of the editor's cached instance; an unknown property returns null. Returns the serialized value as 'result'; use get_script_property_list to discover property names.")
      .category("Scripts")
      .tags({"script", "property", "get"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kGetScriptPropertyParams)
      .handler(script_ops::handle_get_property)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_script_property")
      .desc("Set a property directly on a node: a lightweight alternative to property_set with no undo entry and no type or read-only validation. Requires node_path, property and value; optional type_hint helps deserialize JSON into the right Variant type. Use property_set when undo support and validation matter; use this tool for quick in-memory tweaks that must not touch the undo stack.")
      .category("Scripts")
      .tags({"script", "property", "set"})
      .side_effect(SideEffect::WritesScene)
      .flags(tool_flags::kNone)
      .params(kSetScriptPropertyParams)
      .handler(script_ops::handle_set_property)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("call_script_node")
      .desc("Call a method on a node in the edited scene. Requires node_path and function; optional args array passes arguments. The node's script must be marked @tool to run in the editor, otherwise the call errors — run the game instead for non-tool scripts. Unlike execute_script it runs inside the existing node instance; unlike execute_game_script it cannot reach the running game process.")
      .category("Scripts")
      .tags({"script", "call", "function"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kCallScriptNodeParams)
      .handler(script_ops::handle_call_function)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("reload_script")
      .desc("Reload a GDScript resource from disk: the .gd file is re-read with CACHE_MODE_IGNORE and recompiled, so the editor's cached instance observes the on-disk version instead of its previous source. Requires path; optional keep_state (default false) is passed to the final reload(true/false) — with live script instances (a node already uses the script) keep_state must be true, otherwise the returned Godot Error code is ERR_ALREADY_IN_USE. Returns the Godot Error code as 'result' (0 = OK). Use it after editing a script file externally so the editor picks up the changes.")
      .category("Scripts")
      .tags({"script", "reload"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kReloadScriptParams)
      .handler(script_ops::handle_reload)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("get_script_property_list")
      .desc("List the declared variables of a GDScript file. Requires path; optional fresh (default false) re-reads the .gd file from disk with CACHE_MODE_IGNORE instead of listing the editor's cached instance — use fresh:true right after create_script or an external edit. Returns an array of entries with name, type_id, type name and usage flags, skipping internal and category entries. Use it to discover which properties get_script_property can read from the script.")
      .category("Scripts")
      .tags({"script", "variables", "list"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kGetScriptPropertyListParams)
      .handler(script_ops::handle_get_variable_list)
      .build()));
  return v;
}

} // namespace script_tools
} // namespace godot_autopilot

#endif
