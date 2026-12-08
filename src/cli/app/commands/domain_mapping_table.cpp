#include <string_view>

#include "app/commands/domain_params.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

const DomainParam kGameCaptureParams[] = {
  {DomainParam::Source::kFlag, 0, "--target", "target", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--dir", "save_dir", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--when", "when", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--after-frames", "after_frames", DomainParam::Value::kNumber, nullptr},
  {DomainParam::Source::kFlag, 0, "--scale", "scale", DomainParam::Value::kNumber, nullptr},
  {DomainParam::Source::kFlag, 0, "--save", "save", DomainParam::Value::kBoolean, nullptr},
  {DomainParam::Source::kFlag, 0, "--timeout", "timeout_ms", DomainParam::Value::kText, nullptr},
};

const DomainParam kGameEvalParams[] = {
  {DomainParam::Source::kMergeArgs, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--source", "source_code", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--timeout", "timeout_ms", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kConstant, 0, nullptr, "script_action", DomainParam::Value::kJson, "\"script\""},
};

const DomainParam kGamePlayParams[] = {
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
};

const DomainParam kGameScenarioParams[] = {
  {DomainParam::Source::kMergeArgs, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--timeout", "timeout_ms", DomainParam::Value::kText, nullptr},
};

const DomainParam kGameStartParams[] = {
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
};

const DomainParam kGameStatusParams[] = {
  {DomainParam::Source::kFlag, 0, "--timeout", "timeout_ms", DomainParam::Value::kText, nullptr},
};

const DomainParam kGameStopParams[] = { {DomainParam::Source::kConstant, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr} };

const DomainParam kMonitorExportParams[] = {
  {DomainParam::Source::kPositional, 0, nullptr, "session", DomainParam::Value::kText, nullptr},
};

const DomainParam kMonitorSessionsParams[] = { {DomainParam::Source::kConstant, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr} };

const DomainParam kMonitorStatusParams[] = { {DomainParam::Source::kConstant, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr} };

const DomainParam kResourceGetParams[] = {
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--name", "name", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--property", "property", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--object-id", "object_id", DomainParam::Value::kText, nullptr},
};

const DomainParam kResourceInspectParams[] = {
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--name", "name", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--object-id", "object_id", DomainParam::Value::kText, nullptr},
};

const DomainParam kResourceListParams[] = { {DomainParam::Source::kConstant, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr} };

const DomainParam kResourceMoveParams[] = {
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--to", "new_directory", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--name", "name", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--object-id", "object_id", DomainParam::Value::kText, nullptr},
};

const DomainParam kResourceReadParams[] = {
  {DomainParam::Source::kPositional, 0, nullptr, "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--name", "name", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--object-id", "object_id", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--type-hint", "type_hint", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--raw", "raw", DomainParam::Value::kText, nullptr},
};

const DomainParam kResourceReferencesParams[] = {
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--uid", "uid", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--class", "class_name", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--name", "name", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--object-id", "object_id", DomainParam::Value::kText, nullptr},
};

const DomainParam kResourceRenameParams[] = {
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--to", "new_path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--name", "name", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--object-id", "object_id", DomainParam::Value::kText, nullptr},
};

const DomainParam kResourceSaveParams[] = {
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--name", "name", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--object-id", "object_id", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--dest", "dest_path", DomainParam::Value::kText, nullptr},
};

const DomainParam kResourceTemplatesParams[] = { {DomainParam::Source::kConstant, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr} };

const DomainParam kResourceWatchParams[] = {
  {DomainParam::Source::kPositional, 0, nullptr, "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--name", "name", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--object-id", "object_id", DomainParam::Value::kText, nullptr},
};

const DomainParam kSceneAddParams[] = {
  {DomainParam::Source::kPositional, 0, nullptr, "type", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--type", "type", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--parent", "parent_path", DomainParam::Value::kText, nullptr},
};

const DomainParam kSceneDiffParams[] = {
  {DomainParam::Source::kMergeArgs, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--max-depth", "max_depth", DomainParam::Value::kNumber, nullptr},
  {DomainParam::Source::kConstant, 0, nullptr, "verify", DomainParam::Value::kJson, "true"},
  {DomainParam::Source::kConstant, 0, nullptr, "include_hash", DomainParam::Value::kJson, "true"},
};

const DomainParam kSceneListParams[] = { {DomainParam::Source::kConstant, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr} };

const DomainParam kSceneNodeParams[] = {
  {DomainParam::Source::kMergeArgs, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--type", "type", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--name", "name", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--parent", "parent_path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--props", "properties", DomainParam::Value::kJson, nullptr},
};

const DomainParam kSceneOpenParams[] = {
  {DomainParam::Source::kPositional, 0, nullptr, "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
};

const DomainParam kScenePropertyParams[] = {
  {DomainParam::Source::kMergeArgs, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--property", "property", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--value", "value", DomainParam::Value::kJson, nullptr},
  {DomainParam::Source::kFlag, 0, "--type-hint", "type_hint", DomainParam::Value::kText, nullptr},
};

const DomainParam kSceneTreeParams[] = {
  {DomainParam::Source::kFlag, 0, "--max-depth", "max_depth", DomainParam::Value::kNumber, nullptr},
  {DomainParam::Source::kFlag, 0, "--pattern", "pattern", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--type", "type", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--group", "group", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--include-properties", "include_properties", DomainParam::Value::kBoolean, nullptr},
  {DomainParam::Source::kFlag, 0, "--include-groups", "include_groups", DomainParam::Value::kBoolean, nullptr},
  {DomainParam::Source::kFlag, 0, "--include-hash", "include_hash", DomainParam::Value::kBoolean, nullptr},
};

const DomainParam kSceneVerifyParams[] = {
  {DomainParam::Source::kFlag, 0, "--max-depth", "max_depth", DomainParam::Value::kNumber, nullptr},
  {DomainParam::Source::kFlag, 0, "--pattern", "pattern", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kConstant, 0, nullptr, "verify", DomainParam::Value::kJson, "true"},
};

const DomainParam kScriptAttachParams[] = {
  {DomainParam::Source::kFlag, 0, "--node", "node_path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--script", "script_path", DomainParam::Value::kText, nullptr},
};

const DomainParam kScriptCompileParams[] = {
  {DomainParam::Source::kMergeArgs, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--source", "source_code", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kConstant, 0, nullptr, "dry_run", DomainParam::Value::kJson, "true"},
};

const DomainParam kScriptCreateParams[] = {
  {DomainParam::Source::kMergeArgs, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kPositional, 0, nullptr, "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--extends", "extends", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--source", "source_code", DomainParam::Value::kText, nullptr},
};

const DomainParam kScriptDeleteParams[] = {
  {DomainParam::Source::kPositional, 0, nullptr, "path", DomainParam::Value::kText, nullptr},
};

const DomainParam kScriptListParams[] = {
  {DomainParam::Source::kFlag, 0, "--directory", "directory", DomainParam::Value::kText, nullptr},
};

const DomainParam kScriptPatchParams[] = {
  {DomainParam::Source::kMergeArgs, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--source", "source_code", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--dry-run", "dry_run", DomainParam::Value::kBoolean, nullptr},
};

const DomainParam kScriptReadParams[] = {
  {DomainParam::Source::kPositional, 0, nullptr, "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
};

const DomainParam kScriptReloadParams[] = {
  {DomainParam::Source::kFlag, 0, "--path", "path", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--keep-state", "keep_state", DomainParam::Value::kBoolean, nullptr},
};

const DomainParam kScriptTestParams[] = {
  {DomainParam::Source::kMergeArgs, 0, nullptr, nullptr, DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--directory", "directory", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--pattern", "pattern", DomainParam::Value::kText, nullptr},
  {DomainParam::Source::kFlag, 0, "--timeout", "timeout_ms", DomainParam::Value::kText, nullptr},
};

const DomainParam kTestStatusParams[] = {
  {DomainParam::Source::kPositional, 0, nullptr, "task_id", DomainParam::Value::kText, nullptr},
};

const DomainMapping kGeneratedMappings[] = {
  {"game.capture", "capture_editor_viewport", nullptr, nullptr, nullptr, nullptr, nullptr, kGameCaptureParams, 7},
  {"game.eval", "game_script", nullptr, nullptr, "execute", nullptr, nullptr, kGameEvalParams, 4},
  {"game.play", "editor_scene_control", nullptr, nullptr, "play", nullptr, nullptr, kGamePlayParams, 1},
  {"game.scenario", "game_input", nullptr, nullptr, "sequence", nullptr, nullptr, kGameScenarioParams, 2},
  {"game.start", "editor_scene_control", nullptr, nullptr, "play", nullptr, nullptr, kGameStartParams, 1},
  {"game.status", "get_game_state", nullptr, nullptr, "status", nullptr, nullptr, kGameStatusParams, 1},
  {"game.stop", "editor_scene_control", nullptr, nullptr, "stop", nullptr, nullptr, kGameStopParams, 0},
  {"monitor.export", "game_monitor", nullptr, nullptr, "export", nullptr, nullptr, kMonitorExportParams, 1},
  {"monitor.sessions", "game_monitor", nullptr, nullptr, "sessions", nullptr, nullptr, kMonitorSessionsParams, 0},
  {"monitor.status", "game_monitor", nullptr, nullptr, "status", nullptr, nullptr, kMonitorStatusParams, 0},
  {"resource.get", "resource_property", nullptr, nullptr, "get", nullptr, nullptr, kResourceGetParams, 4},
  {"resource.inspect", "resource_query", nullptr, nullptr, "type", nullptr, nullptr, kResourceInspectParams, 3},
  {"resource.list", "resource_query", nullptr, nullptr, "types", nullptr, nullptr, kResourceListParams, 0},
  {"resource.move", "resource_file", nullptr, nullptr, "move", nullptr, nullptr, kResourceMoveParams, 4},
  {"resource.read", "resource_load", nullptr, nullptr, "load", nullptr, nullptr, kResourceReadParams, 6},
  {"resource.references", "resource_query", nullptr, nullptr, "references", nullptr, nullptr, kResourceReferencesParams, 5},
  {"resource.rename", "resource_file", nullptr, nullptr, "rename", nullptr, nullptr, kResourceRenameParams, 4},
  {"resource.save", "resource_save", nullptr, nullptr, "save", nullptr, nullptr, kResourceSaveParams, 4},
  {"resource.templates", "resource_query", nullptr, nullptr, "types", nullptr, nullptr, kResourceTemplatesParams, 0},
  {"resource.watch", "resource_query", nullptr, nullptr, "exists", nullptr, nullptr, kResourceWatchParams, 4},
  {"scene.add", "create_scene_node", nullptr, nullptr, nullptr, nullptr, nullptr, kSceneAddParams, 3},
  {"scene.diff", "get_scene_tree", nullptr, nullptr, nullptr, nullptr, nullptr, kSceneDiffParams, 4},
  {"scene.list", "get_editor_state", nullptr, nullptr, "open_scenes", nullptr, nullptr, kSceneListParams, 0},
  {"scene.node", "create_scene_node", nullptr, nullptr, nullptr, nullptr, nullptr, kSceneNodeParams, 5},
  {"scene.open", "editor_scene_control", nullptr, nullptr, "open", nullptr, nullptr, kSceneOpenParams, 2},
  {"scene.property", "property_set", nullptr, nullptr, nullptr, nullptr, nullptr, kScenePropertyParams, 5},
  {"scene.tree", "get_scene_tree", nullptr, nullptr, nullptr, nullptr, nullptr, kSceneTreeParams, 7},
  {"scene.verify", "get_scene_tree", nullptr, nullptr, nullptr, nullptr, nullptr, kSceneVerifyParams, 3},
  {"script.attach", "attach_script_to_node", nullptr, nullptr, nullptr, nullptr, nullptr, kScriptAttachParams, 2},
  {"script.compile", "patch_script", nullptr, nullptr, nullptr, nullptr, nullptr, kScriptCompileParams, 4},
  {"script.create", "create_script", nullptr, nullptr, nullptr, nullptr, nullptr, kScriptCreateParams, 5},
  {"script.delete", "resource_file", nullptr, nullptr, "remove", nullptr, nullptr, kScriptDeleteParams, 1},
  {"script.list", "get_editor_files", nullptr, nullptr, "list", nullptr, nullptr, kScriptListParams, 1},
  {"script.patch", "patch_script", nullptr, nullptr, nullptr, nullptr, nullptr, kScriptPatchParams, 4},
  {"script.read", "os_file_text", nullptr, nullptr, "read", nullptr, nullptr, kScriptReadParams, 2},
  {"script.reload", "reload_script", nullptr, nullptr, nullptr, nullptr, nullptr, kScriptReloadParams, 2},
  {"script.test", "run_gdscript_tests", nullptr, nullptr, nullptr, nullptr, nullptr, kScriptTestParams, 4},
  {"test.status", "run_gdscript_tests", nullptr, nullptr, "status", nullptr, nullptr, kTestStatusParams, 1},
};

}  // namespace

const DomainMapping* find_generated_domain_mapping(std::string_view path) {
  for (const DomainMapping& mapping : kGeneratedMappings) {
    if (path == mapping.path) return &mapping;
  }
  return nullptr;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
