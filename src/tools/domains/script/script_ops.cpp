#include "tools/domains/script/script_ops.hpp"
#include "util/scene_path.hpp"
#include "core/observability/log_system.hpp"
#include "core/scene_dirty_tracker.hpp"
#include "tools/domains/debugger/debugger_ops.hpp"
#include "tools/domains/scene/scene_ops.hpp"
#include "util/error_util.hpp"
#include "util/gdscript_wrap.hpp"
#include "util/hash_util.hpp"
#include "util/project_path.hpp"
#include "util/resource_fs.hpp"
#include "util/script_capability.hpp"
#include "util/variant_json.hpp"
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/editor_file_system.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/gd_script.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <string>

namespace godot_autopilot {
namespace script_ops {

int script_load_cache_mode(bool fresh) {
  return fresh ? static_cast<int>(godot::ResourceLoader::CACHE_MODE_IGNORE)
               : static_cast<int>(godot::ResourceLoader::CACHE_MODE_REUSE);
}

bool wants_fresh_load(const godot_autopilot::util::JsonValue &args) {
  const godot_autopilot::util::JsonValue *flag = args.Find("fresh");
  return flag != nullptr && flag->IsBool() && flag->GetBool();
}

uint64_t fnv1a64(const std::string &bytes) {
  return util::fnv1a64(bytes);
}

std::string fnv1a64_hex(const std::string &bytes) {
  return util::fnv1a64_hex(bytes);
}

void collect_autoload_names(std::vector<std::string> &out) {
  out.clear();
  godot::ProjectSettings *settings = godot::ProjectSettings::get_singleton();
  if (settings == nullptr) {
    return;
  }
  const std::string prefix = "autoload/";
  godot::TypedArray<godot::Dictionary> props = settings->get_property_list();
  for (int64_t i = 0; i < props.size(); ++i) {
    godot::Dictionary dict = props[i];
    if (!dict.has("name")) {
      continue;
    }
    const std::string setting = util::to_std(dict["name"].operator godot::String());
    if (setting.size() > prefix.size() &&
        setting.compare(0, prefix.size(), prefix) == 0) {
      out.push_back(setting.substr(prefix.size()));
    }
  }
}

bool try_compile_source(const std::string &source_code,
                        const std::string &path_for_cache,
                        std::string &error_out) {
  godot::Ref<godot::GDScript> script;
  script.instantiate();
  if (script.is_null()) {
    error_out = "failed to create GDScript";
    return false;
  }
  script->set_source_code(godot::String::utf8(source_code.c_str()));
  script->set_path_cache(godot::String(path_for_cache.c_str()));
  size_t compile_log_before = debugger_ops::capture_log_count();
  godot::Error reload_err = script->reload();
  if (reload_err != godot::OK) {
    std::string message = "script compilation failed: ERR_PARSE_ERROR (code " +
                          std::to_string(static_cast<int>(reload_err)) + ")";
    std::string compile_err =
        debugger_ops::capture_new_error_text(compile_log_before);
    if (!compile_err.empty()) {
      message += "\n" + gdscript_wrap::truncate_capture_text(compile_err);
      std::vector<std::string> autoload_names;
      collect_autoload_names(autoload_names);
      message +=
          gdscript_wrap::autoload_global_hint(compile_err, autoload_names);
    }
    error_out = message;
    return false;
  }
  return true;
}

namespace {

constexpr const char *NODE_PATH_HINT =
    " — valid path forms: with scene root name (e.g. 'GameManager/HUD'), "
    "without root name (e.g. 'HUD'), with 'root/' prefix (e.g. "
    "'root/GameManager/HUD'), or absolute (e.g. '/root/GameManager/HUD')";

constexpr int PROPERTY_USAGE_CATEGORY = 0x80;
constexpr int PROPERTY_USAGE_INTERNAL = 0x08;

godot_autopilot::util::JsonValue serialize_resource(const godot::Ref<godot::Resource> &res) {
  if (res.is_null())
    return godot_autopilot::util::JsonValue(nullptr);
  godot_autopilot::util::JsonValue j(godot_autopilot::util::JsonValue::object_tag);
  j["class"] = godot_autopilot::util::JsonValue(util::to_std(res->get_class()));
  j["path"] = godot_autopilot::util::JsonValue(util::to_std(res->get_path()));
  j["object_id"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(res->get_instance_id()));
  j["object_id_str"] = godot_autopilot::util::JsonValue(
      std::to_string(static_cast<int64_t>(res->get_instance_id())));
  return j;
}

bool load_script_resource(const std::string &path, bool fresh,
                          godot::Ref<godot::Script> &out_script,
                          godot_autopilot::util::JsonValue &err_out) {
  auto *loader = godot::ResourceLoader::get_singleton();
  if (!loader) {
    err_out = util::error_json("ResourceLoader not available");
    return false;
  }

  godot::Ref<godot::Resource> res = loader->load(
      godot::String::utf8(path.c_str()), "Script",
      static_cast<godot::ResourceLoader::CacheMode>(
          script_load_cache_mode(fresh)));
  if (res.is_null()) {
    err_out = util::error_json("failed to load script: " + path);
    return false;
  }

  godot::Ref<godot::Script> script = res;
  if (script.is_null()) {
    err_out = util::error_json("loaded resource is not a Script: " + path);
    return false;
  }
  out_script = script;
  return true;
}

bool load_script_or_error(const std::string &path,
                          godot::Ref<godot::Script> &out_script,
                          godot_autopilot::util::JsonValue &err_out) {
  return load_script_resource(path, false, out_script, err_out);
}

bool load_script_fresh(const std::string &path,
                       godot::Ref<godot::Script> &out_script,
                       godot_autopilot::util::JsonValue &err_out) {
  if (!load_script_resource(path, true, out_script, err_out))
    return false;
  out_script->reload(true);
  return true;
}

bool load_script_for_read(const std::string &path, const godot_autopilot::util::JsonValue &args,
                          godot::Ref<godot::Script> &out_script,
                          godot_autopilot::util::JsonValue &err_out) {
  return wants_fresh_load(args)
             ? load_script_fresh(path, out_script, err_out)
             : load_script_or_error(path, out_script, err_out);
}

} // namespace

bool refresh_script_cache(const std::string &path, std::string &error_out) {
  godot::Ref<godot::Script> refreshed;
  godot_autopilot::util::JsonValue refresh_err;
  if (!load_script_fresh(path, refreshed, refresh_err)) {
    const godot_autopilot::util::JsonValue *msg = refresh_err.Find("error");
    error_out = (msg != nullptr && msg->IsString())
                    ? msg->GetString()
                    : std::string("script cache refresh failed");
    return false;
  }
  return true;
}

godot_autopilot::util::JsonValue handle_execute_gdscript(const godot_autopilot::util::JsonValue &args) {
  const godot_autopilot::util::JsonValue *it_expr = args.Find("expression");
  const godot_autopilot::util::JsonValue *it_source = args.Find("source_code");
  if (it_expr != nullptr && it_source != nullptr)
    return util::error_json(
        "invalid parameter: pass only one of expression/source_code");
  const godot_autopilot::util::JsonValue *chosen = it_expr != nullptr ? it_expr : it_source;
  if (chosen == nullptr)
    return util::error_json(
        "missing required parameter: expression or source_code");
  if (!chosen->IsString())
    return util::error_json(
        "invalid parameter: expression or source_code must be a string");
  std::string expression = chosen->GetString();
  if (expression.empty())
    return util::error_json(
        "invalid parameter: expression or source_code must not be empty");

  if (gdscript_wrap::has_unsafe_close_scene_call(expression)) {
    return util::error_json(
        "calling EditorInterface.close_scene() from execute_script is unsafe "
        "(it destroys the executing node and crashes the editor) — use the "
        "close_editor_scene tool instead");
  }

  std::string cleaned = gdscript_wrap::strip_extends_lines(expression);

  std::string wrapped;
  int wrap_offset = 5;
  if (gdscript_wrap::has_top_level_func_def(cleaned)) {

    if (!gdscript_wrap::defines_function_named(cleaned, "_run")) {
      godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
      e["error"] = godot_autopilot::util::JsonValue("multi-function mode requires a func _run() "
                                  "entry point (or convert the function to a lambda variable)");
      return e;
    }
    wrapped = "@tool\nextends Node\n\nvar SceneRoot := "
              "EditorInterface.get_edited_scene_root()\n\n" +
              cleaned + "\n";
  } else {
    gdscript_wrap::WrapResult wrap = gdscript_wrap::wrap_bare_body(
        expression, "_run",
        "var SceneRoot := EditorInterface.get_edited_scene_root()", true);
    if (!wrap.ok) {
      godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
      e["error"] = godot_autopilot::util::JsonValue(wrap.error);
      return e;
    }
    wrapped = wrap.wrapped;
    wrap_offset = wrap.header_lines + 1;
  }

  godot::Ref<godot::GDScript> script;
  script.instantiate();
  if (script.is_null()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("failed to create GDScript instance");
    return e;
  }

  script->set_source_code(godot::String::utf8(wrapped.c_str()));
  size_t compile_log_before = debugger_ops::capture_log_count();
  godot::Error parse_err2 = script->reload();
  if (parse_err2 != godot::OK) {
    std::string message = gdscript_wrap::compose_compile_failure_message(
        "GDScript compilation failed: ERR_PARSE_ERROR (code " +
            std::to_string(static_cast<int>(parse_err2)) + ")",
        debugger_ops::capture_new_error_text(compile_log_before), wrapped,
        [&](const std::string &captured) {
          return gdscript_wrap::truncate_capture_text(
                     gdscript_wrap::map_error_line_numbers(captured,
                                                           wrap_offset)) +
                 "\nerror lines above were mapped from the generated wrapper "
                 "script";
        });
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue(message);
    return e;
  }

  godot::Node *temp_node = memnew(godot::Node);
  temp_node->set_script(godot::Variant(script));

  bool temp_added = false;
  godot::Node *parent_node = nullptr;
  {
    auto *engine = godot::Engine::get_singleton();
    auto *main_loop = engine ? engine->get_main_loop() : nullptr;
    auto *tree = godot::Object::cast_to<godot::SceneTree>(main_loop);
    if (tree) {
      parent_node = godot::Object::cast_to<godot::Node>(tree->get_root());
    }
  }
  if (!parent_node) {
    auto *editor = godot::EditorInterface::get_singleton();
    parent_node = editor ? editor->get_edited_scene_root() : nullptr;
  }
  if (parent_node) {
    parent_node->add_child(temp_node);
    temp_added = true;
  }

  godot::StringName fn_name("_run");
  if (!temp_node->has_method(fn_name)) {
    if (temp_added && temp_node->get_parent())
      temp_node->get_parent()->remove_child(temp_node);
    memdelete(temp_node);
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] =
        godot_autopilot::util::JsonValue("unexpected error: compiled script missing _run method");
    return e;
  }

  size_t log_before = debugger_ops::capture_log_count();
  godot::Variant result = temp_node->call(fn_name);
  std::string new_output_text =
      debugger_ops::capture_new_output_text(log_before);
  std::string new_error_text = debugger_ops::capture_new_error_text(log_before);

  if (temp_added && temp_node->get_parent())
    temp_node->get_parent()->remove_child(temp_node);
  memdelete(temp_node);

  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = VariantJson::serialize(result);
  if (!new_output_text.empty()) {
    r["output"] =
        godot_autopilot::util::JsonValue(gdscript_wrap::truncate_capture_text(new_output_text));
  }
  if (!new_error_text.empty()) {
    std::string errors = gdscript_wrap::truncate_capture_text(new_error_text);
    if (new_error_text.find("Node not found") != std::string::npos) {
      errors += gdscript_wrap::NODE_NOT_FOUND_HINT;
    }
    r["errors"] = godot_autopilot::util::JsonValue(errors);
  }
  return r;
}

godot_autopilot::util::JsonValue handle_load(const godot_autopilot::util::JsonValue &args) {
  auto *it_path = args.Find("path");
  if (!it_path || !it_path->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: path");
    return e;
  }
  std::string path = it_path->GetString();

  godot::Ref<godot::Script> script;
  godot_autopilot::util::JsonValue load_err;
  if (!load_script_for_read(path, args, script, load_err))
    return load_err;

  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = serialize_resource(script);
  return r;
}

godot_autopilot::util::JsonValue handle_create(const godot_autopilot::util::JsonValue &args) {
  auto *it_path = args.Find("path");
  if (!it_path || !it_path->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: path");
    return e;
  }
  auto *it_code = args.Find("source_code");
  if (!it_code || !it_code->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: source_code");
    return e;
  }
  std::string path = it_path->GetString();
  std::string source_code = it_code->GetString();

  const util::ProjectPath checked =
      util::normalize_project_path(path, false, false);
  if (!checked.valid())
    return util::error_detail("path rejected", "path", checked.error,
                              "write only inside the project root");
  path = checked.value;

  bool overwrite = false;
  auto *it_overwrite = args.Find("overwrite");
  if (it_overwrite && it_overwrite->IsBool())
    overwrite = it_overwrite->GetBool();

  bool file_exists_on_disk =
      godot::FileAccess::file_exists(godot::String(path.c_str()));
  if (!overwrite && file_exists_on_disk) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("file already exists: " + path +
                                " — pass overwrite=true to replace it");
    return e;
  }

  std::string compile_error;
  if (!try_compile_source(source_code, path, compile_error)) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue(compile_error);
    return e;
  }

  godot::Ref<godot::GDScript> script;
  script.instantiate();
  if (script.is_null()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("failed to create GDScript");
    return e;
  }

  script->set_source_code(godot::String::utf8(source_code.c_str()));
  script->set_path_cache(godot::String(path.c_str()));
  if (script->reload() != godot::OK) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue(compile_error.empty()
                                    ? std::string("script compilation failed")
                                    : compile_error);
    return e;
  }

  auto *saver = godot::ResourceSaver::get_singleton();
  if (!saver) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("ResourceSaver not available");
    return e;
  }

  std::string dir_created;
  std::string dir_error;
  if (!resource_fs::ensure_parent_directory(path, dir_created, dir_error)) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue(dir_error);
    return e;
  }

  godot::Error err = saver->save(script, godot::String(path.c_str()));
  if (err != godot::OK) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("failed to save script, error code: " +
                                std::to_string(static_cast<int>(err)));
    godot_autopilot::util::JsonValue details(godot_autopilot::util::JsonValue::object_tag);
    details["code"] = godot_autopilot::util::JsonValue("script_save_failed");
    details["path"] = godot_autopilot::util::JsonValue(path);
    details["io_error"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(err));
    e["structured_error"] = std::move(details);
    return e;
  }

  resource_fs::GodotTextWriteFs file_system;
  const resource_fs::TextWriteResult write_result =
      resource_fs::verify_text_file(path, source_code, file_system);
  if (!write_result.ok) {
    godot_autopilot::util::JsonValue e = util::error_json(
        "script write verification failed: " + write_result.message);
    godot_autopilot::util::JsonValue details(godot_autopilot::util::JsonValue::object_tag);
    details["code"] = godot_autopilot::util::JsonValue(
        resource_fs::text_write_failure_code(write_result.failure));
    details["path"] = godot_autopilot::util::JsonValue(path);
    details["io_error"] =
        godot_autopilot::util::JsonValue(static_cast<int64_t>(write_result.io_error));
    details["expected_bytes"] =
        godot_autopilot::util::JsonValue(static_cast<int64_t>(write_result.expected_bytes));
    if (write_result.actual_bytes >= 0) {
      details["actual_bytes"] =
          godot_autopilot::util::JsonValue(static_cast<int64_t>(write_result.actual_bytes));
    }
    e["structured_error"] = std::move(details);
    return e;
  }
  const bool verified = true;
  const bool readback = true;
  const std::string read_back = source_code;

  std::string cache_refresh_error;
  bool cache_refreshed = refresh_script_cache(path, cache_refresh_error);
  auto *editor = godot::EditorInterface::get_singleton();
  if (editor) {
    auto *efs = editor->get_resource_filesystem();
    if (efs) {

      efs->update_file(godot::String(path.c_str()));
    }
  }

  godot_autopilot::util::JsonValue j(godot_autopilot::util::JsonValue::object_tag);
  j["path"] = godot_autopilot::util::JsonValue(path);
  j["class"] = godot_autopilot::util::JsonValue("GDScript");
  j["overwritten"] = godot_autopilot::util::JsonValue(file_exists_on_disk);
  j["verified"] = godot_autopilot::util::JsonValue(verified);
  j["readback"] = godot_autopilot::util::JsonValue(readback);
  if (readback) {
    j["disk_bytes"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(read_back.size()));
    j["content_hash"] = godot_autopilot::util::JsonValue(fnv1a64_hex(read_back));
    j["content_hash_algo"] = godot_autopilot::util::JsonValue(content_hash_algo_name());
  }
  j["cache_refreshed"] = godot_autopilot::util::JsonValue(cache_refreshed);
  if (!cache_refreshed) {
    j["cache_refresh_error"] = godot_autopilot::util::JsonValue(cache_refresh_error);
  }
  godot::StringName global_name = script->get_global_name();
  if (global_name != godot::StringName()) {
    j["global_class_name"] =
        godot_autopilot::util::JsonValue(util::to_std(godot::String(global_name)));

    j["global_class_hint"] = godot_autopilot::util::JsonValue(
        "global class registration may be delayed — cross-script references "
        "may need preload() or a filesystem rescan");
  }
  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = std::move(j);
  r["note"] = godot_autopilot::util::JsonValue(
      "editor cache was refreshed for this file; if a game is running with the "
      "old script, call reload_game_scripts first and then "
      "reload_current_scene (or retry the operation) — reloading the scene "
      "alone does not guarantee the on-disk version is re-read "
      "(CACHE_MODE_REUSE)");
  return r;
}

godot_autopilot::util::JsonValue handle_attach_to_node(const godot_autopilot::util::JsonValue &args) {
  auto *it_node = args.Find("node_path");
  auto *it_script = args.Find("script_path");
  if (!it_node || !it_node->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: node_path");
    return e;
  }
  if (!it_script || !it_script->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: script_path");
    return e;
  }
  std::string node_path = it_node->GetString();
  std::string script_path = it_script->GetString();

  godot::Node *root = nullptr;
  if (auto *editor = godot::EditorInterface::get_singleton()) {
    root = editor->get_edited_scene_root();
  }
  std::string hint;
  godot::Node *node = util::resolve_scene_node(node_path, root, &hint);
  if (!node) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("node not found: " + node_path +
                                NODE_PATH_HINT + " — " + hint);
    return e;
  }

  godot::Ref<godot::Script> script;
  godot_autopilot::util::JsonValue load_err;
  if (!load_script_fresh(script_path, script, load_err))
    return load_err;

  auto *editor = godot::EditorInterface::get_singleton();
  auto *undo_redo = editor ? editor->get_editor_undo_redo() : nullptr;
  if (undo_redo) {
    undo_redo->create_action("Attach Script");
    undo_redo->add_do_method(node, godot::StringName("set_script"),
                             godot::Variant(script));
    undo_redo->add_undo_method(node, godot::StringName("set_script"),
                               node->get_script());
    undo_redo->commit_action();
  } else {
    node->set_script(godot::Variant(script));
  }
  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = godot_autopilot::util::JsonValue("script attached to " + node_path);
  const script_capability::Result capability =
      script_capability::inspect_loaded(script);
  r["instantiated"] = godot_autopilot::util::JsonValue(capability.editor_runnable);
  r["editor_runnable"] = godot_autopilot::util::JsonValue(capability.editor_runnable);
  r["runtime_mountable"] = godot_autopilot::util::JsonValue(capability.runtime_mountable);
  r["code"] = godot_autopilot::util::JsonValue(script_capability::code_name(capability.code));
  scene_dirty_tracker::mark_scene_modified();
  util::add_scene_info_fields(r, util::edited_scene_info());
  if (!capability.editor_runnable && capability.runtime_mountable) {
    r["note"] = godot_autopilot::util::JsonValue(
        "runtime-only script: it runs in the game, not in the editor");
  } else if (!capability.runtime_mountable) {
    r["note"] = godot_autopilot::util::JsonValue(
        "script is not mountable: " +
        std::string(script_capability::code_name(capability.code)));
  }
  return r;
}

godot_autopilot::util::JsonValue handle_detach_from_node(const godot_autopilot::util::JsonValue &args) {
  auto *it_node = args.Find("node_path");
  if (!it_node || !it_node->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: node_path");
    return e;
  }
  std::string node_path = it_node->GetString();

  godot::Node *root = nullptr;
  if (auto *editor = godot::EditorInterface::get_singleton()) {
    root = editor->get_edited_scene_root();
  }
  std::string hint;
  godot::Node *node = util::resolve_scene_node(node_path, root, &hint);
  if (!node) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("node not found: " + node_path +
                                NODE_PATH_HINT + " — " + hint);
    return e;
  }

  auto *editor = godot::EditorInterface::get_singleton();
  auto *undo_redo = editor ? editor->get_editor_undo_redo() : nullptr;
  if (undo_redo) {
    undo_redo->create_action("Detach Script");
    undo_redo->add_do_method(node, godot::StringName("set_script"),
                             godot::Variant());
    undo_redo->add_undo_method(node, godot::StringName("set_script"),
                               node->get_script());
    undo_redo->commit_action();
  } else {
    node->set_script(godot::Variant());
  }
  scene_dirty_tracker::mark_scene_modified();
  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = godot_autopilot::util::JsonValue("script detached from " + node_path);
  util::add_scene_info_fields(r, util::edited_scene_info());
  return r;
}

godot_autopilot::util::JsonValue handle_get_property(const godot_autopilot::util::JsonValue &args) {
  auto *it_prop = args.Find("property");
  if (!it_prop || !it_prop->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: property");
    return e;
  }
  std::string property = it_prop->GetString();

  auto *it_path = args.Find("script_path");
  if (it_path && it_path->IsString()) {
    std::string script_path = it_path->GetString();
    godot::Ref<godot::Script> script;
    godot_autopilot::util::JsonValue load_err;
    if (!load_script_for_read(script_path, args, script, load_err))
      return load_err;

    godot::StringName prop_name(property.c_str());
    godot::Variant val = script->get_property_default_value(prop_name);
    godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
    r["result"] = VariantJson::serialize(val);
    return r;
  }

  auto *it_node = args.Find("node_path");
  if (it_node && it_node->IsString()) {
    std::string node_path = it_node->GetString();
    godot::Node *root = nullptr;
    if (auto *editor = godot::EditorInterface::get_singleton()) {
      root = editor->get_edited_scene_root();
    }
    std::string hint;
    godot::Node *node = util::resolve_scene_node(node_path, root, &hint);
    if (!node) {
      godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
      e["error"] = godot_autopilot::util::JsonValue("node not found: " + node_path +
                                  NODE_PATH_HINT + " — " + hint);
      return e;
    }
    godot::StringName prop_name(property.c_str());
    godot::Variant val = node->get(prop_name);
    godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
    r["result"] = VariantJson::serialize(val);
    return r;
  }

  godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
  e["error"] = godot_autopilot::util::JsonValue("must provide either script_path or node_path");
  return e;
}

godot_autopilot::util::JsonValue handle_set_property(const godot_autopilot::util::JsonValue &args) {
  auto *it_node = args.Find("node_path");
  auto *it_prop = args.Find("property");
  auto *it_val = args.Find("value");
  if (!it_node || !it_node->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: node_path");
    return e;
  }
  if (!it_prop || !it_prop->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: property");
    return e;
  }
  if (!it_val) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: value");
    return e;
  }
  std::string node_path = it_node->GetString();
  std::string property = it_prop->GetString();

  godot::Node *root = nullptr;
  if (auto *editor = godot::EditorInterface::get_singleton()) {
    root = editor->get_edited_scene_root();
  }
  std::string hint;
  godot::Node *node = util::resolve_scene_node(node_path, root, &hint);
  if (!node) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("node not found: " + node_path +
                                NODE_PATH_HINT + " — " + hint);
    return e;
  }

  std::string type_hint;
  auto *it_hint = args.Find("type_hint");
  if (it_hint && it_hint->IsString()) {
    type_hint = it_hint->GetString();
  }

  godot::StringName prop_name(property.c_str());
  godot::Variant value = VariantJson::deserialize(*it_val, type_hint);
  node->set(prop_name, value);
  scene_dirty_tracker::mark_scene_modified();

  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = godot_autopilot::util::JsonValue("ok");
  util::add_scene_info_fields(r, util::edited_scene_info());
  return r;
}

godot_autopilot::util::JsonValue handle_call_function(const godot_autopilot::util::JsonValue &args) {
  auto *it_node = args.Find("node_path");
  if (!it_node || !it_node->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: node_path");
    return e;
  }
  auto *it_func = args.Find("function");
  if (!it_func || !it_func->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: function");
    return e;
  }
  std::string node_path = it_node->GetString();
  std::string function = it_func->GetString();

  godot::Node *root = nullptr;
  if (auto *editor = godot::EditorInterface::get_singleton()) {
    root = editor->get_edited_scene_root();
  }
  std::string hint;
  godot::Node *node = util::resolve_scene_node(node_path, root, &hint);
  if (!node) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("node not found: " + node_path +
                                NODE_PATH_HINT + " — " + hint);
    return e;
  }

  godot::Ref<godot::Script> script = node->get_script();
  if (script.is_valid() && !script->can_instantiate()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] =
        godot_autopilot::util::JsonValue("script is not instantiable in the editor: " +
                       util::to_std(script->get_path()) +
                       " — scripts must be marked @tool to run in the editor, "
                       "or run the game to execute non-tool scripts");
    return e;
  }

  godot::StringName func_name(function.c_str());
  if (!node->has_method(func_name)) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("method not found: " + function + " on node " +
                                node_path);
    return e;
  }

  godot::Array args_arr;
  auto *it_arr = args.Find("args");
  if (!it_arr || !it_arr->IsArray()) {
    it_arr = args.Find("arguments");
  }
  if (it_arr && it_arr->IsArray()) {
    const auto &arr = it_arr->GetArray();
    for (const auto &a : arr) {
      args_arr.append(VariantJson::deserialize(a));
    }
  }

  godot::Variant result = node->callv(func_name, args_arr);
  if (result.get_type() == godot::Variant::NIL && script.is_valid() &&
      !script->can_instantiate()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] =
        godot_autopilot::util::JsonValue("method call failed on node " + node_path +
                       ": script instance unavailable in the editor — scripts "
                       "must be marked @tool to run in the editor, or run the "
                       "game to execute non-tool scripts");
    return e;
  }

  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = VariantJson::serialize(result);
  return r;
}

godot_autopilot::util::JsonValue handle_reload(const godot_autopilot::util::JsonValue &args) {
  auto *it_path = args.Find("path");
  if (!it_path || !it_path->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: path");
    return e;
  }
  std::string path = it_path->GetString();

  bool keep_state = false;
  auto *ks = args.Find("keep_state");
  if (ks && ks->IsBool())
    keep_state = ks->GetBool();

  godot::Ref<godot::Script> script;
  godot_autopilot::util::JsonValue load_err;
  if (!load_script_fresh(path, script, load_err))
    return load_err;

  godot::Error reload_result = script->reload(keep_state);
  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(reload_result));
  return r;
}

godot_autopilot::util::JsonValue handle_get_variable_list(const godot_autopilot::util::JsonValue &args) {
  auto *it_path = args.Find("path");
  if (!it_path || !it_path->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: path");
    return e;
  }
  std::string path = it_path->GetString();

  godot::Ref<godot::Script> script;
  godot_autopilot::util::JsonValue load_err;
  if (!load_script_for_read(path, args, script, load_err))
    return load_err;

  godot::TypedArray<godot::Dictionary> props = script->get_script_property_list();
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::array_tag);
  for (int64_t i = 0; i < props.size(); i++) {
    godot::Dictionary dict = props[i];
    int usage = 0;
    if (dict.has("usage")) {
      usage = static_cast<int>(dict["usage"]);
    }
    if ((usage & PROPERTY_USAGE_CATEGORY) != 0 ||
        (usage & PROPERTY_USAGE_INTERNAL) != 0) {
      continue;
    }
    godot_autopilot::util::JsonValue item(godot_autopilot::util::JsonValue::object_tag);
    item["usage"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(usage));
    if (dict.has("name")) {
      item["name"] =
          godot_autopilot::util::JsonValue(util::to_std(dict["name"].operator godot::String()));
    }
    if (dict.has("type")) {
      int type_id = static_cast<int>(dict["type"]);
      item["type_id"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(type_id));
      item["type"] = godot_autopilot::util::JsonValue(util::to_std(godot::Variant::get_type_name(
          static_cast<godot::Variant::Type>(type_id))));
    }
    result.PushBack(std::move(item));
  }

  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = std::move(result);
  return r;
}

} // namespace script_ops
} // namespace godot_autopilot
