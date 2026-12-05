#include "tools/domains/editor/editor_ops.hpp"
#include "tools/base/job_wait.hpp"
#include "tools/domains/editor/csharp_build_result.hpp"
#include "tools/domains/os/os_ops.hpp"
#include "runtime/gda_protocol.hpp"
#include "util/scene_path.hpp"
#include "util/scene_verify.hpp"
#include "core/config.hpp"
#include "core/editor_readiness.hpp"
#include "core/observability/log_system.hpp"
#include "core/observability/sanitize_policy.hpp"
#include "core/scene_dirty_tracker.hpp"
#include "tools/base/dispatch.hpp"
#include "util/csharp_project_setup.hpp"
#include "tools/base/runtime_ops.hpp"
#include "util/dotnet_env.hpp"
#include "util/error_util.hpp"
#include "util/input_guards.hpp"
#include "util/script_capability.hpp"
#include "util/variant_json.hpp"
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/editor_file_system.hpp>
#include <godot_cpp/classes/editor_file_system_directory.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_selection.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/object.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/classes/script.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include "util/console_encoding.hpp"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace godot_autopilot {
namespace editor_ops {

using JV = godot_autopilot::util::JsonValue;

namespace {

std::vector<std::string> collect_execute_output_lines(
    const godot::Array &output) {
  std::vector<std::string> lines;
  for (int64_t i = 0; i < output.size(); ++i) {
    godot::Variant element = output[i];
    if (element.get_type() == godot::Variant::PACKED_STRING_ARRAY) {
      godot::PackedStringArray packed = element;
      for (int64_t j = 0; j < packed.size(); ++j)
        lines.push_back(util::decode_console_output(util::to_std(packed[j])));
      continue;
    }
    if (element.get_type() != godot::Variant::STRING)
      continue;
    std::string blob =
        util::decode_console_output(util::to_std(godot::String(element)));
    size_t start = 0;
    while (start <= blob.size()) {
      size_t end = blob.find('\n', start);
      std::string line = end == std::string::npos
                             ? blob.substr(start)
                             : blob.substr(start, end - start);
      if (!line.empty() && line.back() == '\r')
        line.pop_back();
      if (!line.empty())
        lines.push_back(line);
      if (end == std::string::npos)
        break;
      start = end + 1;
    }
  }
  return lines;
}

constexpr const char *kDotnetUiLanguageEnvName = "DOTNET_CLI_UI_LANGUAGE";
constexpr const char *kDotnetUiLanguageEnglish = "en";

struct DotnetUiLanguageGuard {
  godot::OS *os = nullptr;
  godot::String variable;
  godot::String previous_value;

  explicit DotnetUiLanguageGuard(godot::OS *p_os)
      : os(p_os), variable(kDotnetUiLanguageEnvName),
        previous_value(os->get_environment(variable)) {
    os->set_environment(variable, godot::String(kDotnetUiLanguageEnglish));
  }

  DotnetUiLanguageGuard(const DotnetUiLanguageGuard &) = delete;
  DotnetUiLanguageGuard &operator=(const DotnetUiLanguageGuard &) = delete;

  ~DotnetUiLanguageGuard() {
    if (previous_value.is_empty())
      os->unset_environment(variable);
    else
      os->set_environment(variable, previous_value);
  }
};


godot_autopilot::util::JsonValue probe_editor_assembly(const std::string &probe_script) {
  godot_autopilot::util::JsonValue probe(godot_autopilot::util::JsonValue::object_tag);
  probe["path"] = godot_autopilot::util::JsonValue(probe_script);
  const dotnet_env::DotnetProbe env = dotnet_env::probe_current();
  const bool is_dotnet_editor = dotnet_env::is_dotnet_environment(env);
  probe["is_dotnet_editor"] = godot_autopilot::util::JsonValue(is_dotnet_editor);
  bool can_instantiate = false;
  bool runtime_mountable = false;
  std::string probe_code = script_capability::code_name(
      script_capability::Code::kNotLoadable);
  std::string base_class;
  std::string state = "unavailable";
  std::string hint;
  if (!is_dotnet_editor) {
    hint = "the editor is not a .NET build, so C# scripts cannot load here; "
           "build and run the game with a .NET editor to use C# classes";
  } else {
    godot::ResourceLoader *loader = godot::ResourceLoader::get_singleton();
    if (!loader) {
      hint = "ResourceLoader not available";
    } else {
      godot::Ref<godot::Resource> loaded = loader->load(
          godot::String::utf8(probe_script.c_str()), "Script",
          godot::ResourceLoader::CACHE_MODE_IGNORE);
      godot::Script *script =
          loaded.is_valid()
              ? godot::Object::cast_to<godot::Script>(loaded.ptr())
              : nullptr;
      if (!script) {
        hint = "the script resource did not load in the editor; re-run "
               "build_csharp_assembly and read get_debugger_log for C# errors";
      } else {
        const script_capability::Result capability =
            script_capability::inspect_loaded(loaded);
        can_instantiate = capability.editor_runnable;
        runtime_mountable = capability.runtime_mountable;
        probe_code = script_capability::code_name(capability.code);
        base_class = capability.base_class;
        state = "available";
        if (capability.code == script_capability::Code::kClassMissing) {
          hint = "the loaded editor assembly does not expose this class yet; "
                 "click Build in the editor toolbar or restart the editor, "
                 "then probe again";
        } else if (capability.code == script_capability::Code::kRuntimeOnly) {
          hint = "non-tool C# script: runtime-mountable but not runnable in "
                 "the editor";
        } else if (!capability.runtime_mountable) {
          hint = std::string("script is not mountable: ") +
                 script_capability::code_name(capability.code);
        }
      }
    }
  }
  probe["state"] = godot_autopilot::util::JsonValue(state);
  probe["can_instantiate"] = godot_autopilot::util::JsonValue(can_instantiate);
  probe["editor_runnable"] = godot_autopilot::util::JsonValue(can_instantiate);
  probe["runtime_mountable"] = godot_autopilot::util::JsonValue(runtime_mountable);
  probe["code"] = godot_autopilot::util::JsonValue(probe_code);
  probe["base_class"] = godot_autopilot::util::JsonValue(base_class);
  if (!hint.empty())
    probe["hint"] = godot_autopilot::util::JsonValue(hint);
  if (state == "unavailable")
    probe["unavailable"] = godot_autopilot::util::JsonValue(true);
  return probe;
}

} // namespace

namespace {
const char *kBuildCsharpNote =
    "This tool only triggers C# project compilation; it does not perform the assembly hot reload that clicking Build in the editor performs."
    "GDExtension (C++) has no public API to trigger C# assembly reload inside the editor; that capability lives inside engine "
    "modules/mono and is not callable from GDExtension. Use this tool for CI or command-line build verification; to validate rendering after changing editor-side "
    "classes or signatures, the user must still click Build in the editor or restart it. After a build the result returns "
    "next_action and restart_required (true when success=true, regardless of whether a game is running); "
    "passing probe_script loads that .cs file and reports editor_assembly_probe.can_instantiate "
    "to determine whether the editor has loaded an updated assembly.";
} // namespace

godot_autopilot::util::JsonValue handle_build_csharp_assembly(const godot_autopilot::util::JsonValue &args) {
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "build_csharp_assembly called");
  bool wait = false;
  int64_t timeout_ms = GDA_MAX_GAME_OP_TIMEOUT_MS;
  std::string probe_script;
  if (args.IsObject()) {
    for (const auto &entry : args.GetObject()) {
      if (entry.first != "wait" && entry.first != "timeout_ms" &&
          entry.first != "probe_script") {
        return util::error_json(
            "unknown parameter for build_csharp_assembly: " + entry.first);
      }
    }
  }
  auto *wait_p = args.Find("wait");
  if (wait_p) {
    if (!wait_p->IsBool()) {
      return util::error_json("wait must be a boolean");
    }
    wait = wait_p->GetBool();
  }
  auto *timeout_p = args.Find("timeout_ms");
  if (timeout_p) {
    if (!wait) {
      return util::error_json("timeout_ms only applies when wait=true");
    }
    if (!timeout_p->IsInt() || timeout_p->GetInt() <= 0 ||
        timeout_p->GetInt() > GDA_MAX_GAME_OP_TIMEOUT_MS) {
      return util::error_json("timeout_ms must be an integer between 1 and " +
                              std::to_string(GDA_MAX_GAME_OP_TIMEOUT_MS));
    }
    timeout_ms = timeout_p->GetInt();
  }
  (void)timeout_ms;
  auto *probe_p = args.Find("probe_script");
  if (probe_p) {
    if (!probe_p->IsString())
      return util::error_json("probe_script must be a string");
    probe_script = probe_p->GetString();
    const bool res_prefix = probe_script.rfind("res://", 0) == 0;
    const bool cs_suffix =
        probe_script.size() > 8 &&
        probe_script.compare(probe_script.size() - 3, 3, ".cs") == 0;
    if (!res_prefix || !cs_suffix)
      return util::error_json(
          "probe_script must be a res:// path ending in .cs, e.g. "
          "res://scripts/Player.cs");
  }
  std::string project_file;
  godot::Ref<godot::DirAccess> da = godot::DirAccess::open("res://");
  if (!da.is_null()) {
    da->list_dir_begin();
    godot::String entry = da->get_next();
    while (entry != godot::String()) {
      if (entry != "." && entry != ".." && !da->current_is_dir() &&
          (entry.ends_with(".csproj") || entry.ends_with(".sln"))) {
        project_file = "res://" + util::to_std(entry);
        break;
      }
      entry = da->get_next();
    }
    da->list_dir_end();
  }
  if (project_file.empty())
    return csharp_setup::missing_project_short_error();
  auto *os = godot::OS::get_singleton();
  if (!os)
    return util::error_json("OS singleton not available");
  auto *settings = godot::ProjectSettings::get_singleton();
  if (!settings)
    return util::error_json("ProjectSettings singleton not available");
  std::string project_path =
      util::to_std(settings->globalize_path(godot::String(project_file.c_str())));
  if (project_path.empty())
    return util::error_json("failed to convert the project file path to a system absolute path: " +
                            project_file);
  std::string command = "dotnet build --nologo " + project_file;
  if (!wait) {
    godot::PackedStringArray argv;
    argv.append("build");
    argv.append("--nologo");
    argv.append(godot::String(project_path.c_str()));
    int32_t pid = os->create_process("dotnet", argv);
    godot_autopilot::util::JsonValue inner(godot_autopilot::util::JsonValue::object_tag);
    inner["project_file"] = godot_autopilot::util::JsonValue(project_file);
    inner["project_path"] = godot_autopilot::util::JsonValue(project_path);
    inner["command"] = godot_autopilot::util::JsonValue(command);
    inner["pid"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(pid));
    inner["note"] = godot_autopilot::util::JsonValue(kBuildCsharpNote);
    inner["started"] = godot_autopilot::util::JsonValue(pid > 0);
    const auto *editor = godot::EditorInterface::get_singleton();
    inner["game_running"] = godot_autopilot::util::JsonValue(
        editor != nullptr && editor->is_playing_scene());
    godot_autopilot::util::JsonValue next_action(godot_autopilot::util::JsonValue::array_tag);
    next_action.PushBack(godot_autopilot::util::JsonValue(
        "wait for the launch to finish, then call build_csharp_assembly again "
        "with wait=true to read exit_code, success and errors"));
    if (pid > 0) {
      next_action.PushBack(godot_autopilot::util::JsonValue(
          "after the build succeeds, restart the running game process and "
          "click Build in the editor toolbar or restart the editor — the "
          "loaded assemblies are not hot-reloaded"));
    }
    inner["next_action"] = std::move(next_action);
    inner["restart_required"] = godot_autopilot::util::JsonValue(pid > 0);
    if (!probe_script.empty())
      inner["editor_assembly_probe"] = probe_editor_assembly(probe_script);
    godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
    r["result"] = std::move(inner);
    if (pid <= 0) {
      r["error"] = godot_autopilot::util::JsonValue(
          "failed to start dotnet (SDK missing or not on PATH?); make sure the .NET SDK is installed and "
          "dotnet is available on PATH");
    }
    LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                              "build_csharp_assembly completed");
    return r;
  }
  godot::PackedStringArray build_args;
  build_args.append("build");
  build_args.append("--nologo");
  build_args.append(godot::String(project_path.c_str()));
  const auto *editor = godot::EditorInterface::get_singleton();
  const bool game_running = editor != nullptr && editor->is_playing_scene();
  godot_autopilot::util::JsonValue probe;
  if (!probe_script.empty())
    probe = probe_editor_assembly(probe_script);
  int64_t op_id = -1;
  {
    DotnetUiLanguageGuard english_ui_language(os);
    op_id = os_ops::start_csharp_build(godot::String("dotnet"), build_args);
  }
  if (op_id < 0) {
    return util::error_json("failed to start dotnet build process");
  }
  godot_autopilot::util::JsonValue wait_meta(JV::object_tag);
  wait_meta["kind"] = JV("csharp_build");
  wait_meta["id"] = JV(op_id);
  wait_meta["timeout_ms"] = JV(timeout_ms);
  wait_meta["project_file"] = JV(project_file);
  wait_meta["project_path"] = JV(project_path);
  wait_meta["command"] = JV(command);
  wait_meta["game_running"] = JV(game_running);
  wait_meta["probe"] = std::move(probe);
  wait_meta["has_probe"] = JV(!probe_script.empty());
  const std::string task_id =
      job_wait::start("csharp_build", 0, timeout_ms, wait_meta.Dump());
  godot_autopilot::util::JsonValue marker =
      job_wait::mark(task_id, 0, timeout_ms);
  return marker;
}

godot_autopilot::util::JsonValue wait_csharp_build(const godot_autopilot::util::JsonValue &wait_ctx,
                                 int64_t timeout_ms) {
  const JV *id_p = wait_ctx.Find("id");
  const int64_t op_id = (id_p && id_p->IsInt()) ? id_p->GetInt() : 0;
  const JV process = os_ops::wait_os_process(op_id, timeout_ms);
  const JV *err = process.Find("error");
  if (err != nullptr) return process;

  const JV *exit_p = process.Find("exit_code");
  const int64_t exit_code =
      (exit_p && exit_p->IsInt()) ? exit_p->GetInt() : -1;
  const JV *stdout_p = process.Find("stdout");
  const std::string combined =
      (stdout_p && stdout_p->IsString()) ? stdout_p->GetString() : std::string();
  const JV *stderr_p = process.Find("stderr");
  const std::string stderr_text =
      (stderr_p && stderr_p->IsString()) ? stderr_p->GetString() : std::string();
  const std::string all_output =
      stderr_text.empty() ? combined : (combined.empty() ? stderr_text : combined + "\n" + stderr_text);

  std::vector<std::string> output_lines;
  std::string line_buf;
  for (size_t idx = 0; idx <= all_output.size(); ++idx) {
    char ch = (idx < all_output.size()) ? all_output[idx] : '\n';
    if (ch == '\n' || ch == '\r') {
      if (!line_buf.empty()) output_lines.push_back(line_buf);
      line_buf.clear();
    } else {
      line_buf += ch;
    }
  }
  const auto errors = editor_ops_detail::scan_error_lines(output_lines, 50);
  const auto digest = editor_ops_detail::truncate_digest(
      all_output, sanitize_policy::enabled() ? 4000 : 64000);

  auto str_field = [&](const char *key) -> std::string {
    const JV *p = wait_ctx.Find(key);
    return (p && p->IsString()) ? p->GetString() : std::string();
  };
  const std::string project_file = str_field("project_file");
  const std::string project_path = str_field("project_path");
  const std::string command = str_field("command");
  const JV *game_p = wait_ctx.Find("game_running");
  const bool game_running = game_p && game_p->IsBool() && game_p->GetBool();

  JV errors_arr(JV::array_tag);
  for (const std::string &line : errors.errors) errors_arr.PushBack(JV(line));
  JV inner(JV::object_tag);
  inner["project_file"] = JV(project_file);
  inner["project_path"] = JV(project_path);
  inner["command"] = JV(command);
  inner["exit_code"] = JV(exit_code);
  inner["success"] = JV(exit_code == 0);
  inner["game_running"] = JV(game_running);
  inner["restart_required"] = JV(exit_code == 0);
  JV next_action(JV::array_tag);
  if (exit_code == 0) {
    next_action.PushBack(JV(
        "restart the running game process (stop_editor_playing, then "
        "play_editor_current_scene) so it loads the rebuilt assembly"));
    next_action.PushBack(JV(
        "click Build in the editor toolbar or restart the editor to load the "
        "rebuilt assembly in the editor, then probe again with probe_script"));
  } else {
    next_action.PushBack(JV(
        "fix the C# compile errors listed in errors, then call "
        "build_csharp_assembly again with wait=true"));
    next_action.PushBack(JV(
        "when output_digest is empty, check dotnet_environment and "
        "get_debugger_log for a missing SDK or project file"));
  }
  inner["next_action"] = std::move(next_action);
  const JV *has_probe = wait_ctx.Find("has_probe");
  if (has_probe && has_probe->IsBool() && has_probe->GetBool()) {
    const JV *probe_p = wait_ctx.Find("probe");
    if (probe_p) inner["editor_assembly_probe"] = *probe_p;
  }
  inner["errors"] = std::move(errors_arr);
  inner["output_digest"] = JV(digest.text);
  inner["output_empty"] = JV(all_output.empty());
  if (all_output.empty()) {
    inner["output_hint"] = JV(
        "dotnet produced no capturable output: exit_code=" +
        std::to_string(exit_code) +
        " (-1 means the process failed to start, commonly because dotnet is not on PATH; 0 with no output means the build"
        "produced no log)");
  }
  if (digest.truncated) inner["output_truncated"] = JV(true);
  if (errors.truncated) inner["errors_truncated"] = JV(true);
  inner["note"] = JV(kBuildCsharpNote);
  JV r(JV::object_tag);
  r["result"] = std::move(inner);
  return r;
}

godot_autopilot::util::JsonValue handle_dotnet_environment(const godot_autopilot::util::JsonValue &) {
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "dotnet_environment called");
  std::string project_file;
  godot::Ref<godot::DirAccess> da = godot::DirAccess::open("res://");
  if (!da.is_null()) {
    da->list_dir_begin();
    godot::String entry = da->get_next();
    while (entry != godot::String()) {
      if (entry != "." && entry != ".." && !da->current_is_dir() &&
          (entry.ends_with(".csproj") || entry.ends_with(".sln"))) {
        project_file = "res://" + util::to_std(entry);
        break;
      }
      entry = da->get_next();
    }
    da->list_dir_end();
  }
  auto *os = godot::OS::get_singleton();
  if (!os)
    return util::error_json("OS singleton not available");
  godot::PackedStringArray version_args;
  version_args.append(godot::String("--version"));
  godot::Array output;
  output.append(godot::PackedStringArray());
  int32_t exit_code =
      os->execute(godot::String("dotnet"), version_args, output, true);
  if (exit_code != 0)
    return util::error_json("failed to start dotnet (SDK missing or not on PATH?); make sure the .NET SDK is installed and dotnet is available on PATH");
  std::string dotnet_version;
  {
    std::vector<std::string> version_lines = collect_execute_output_lines(output);
    if (!version_lines.empty()) {
      godot::String first = godot::String(version_lines.front().c_str());
      dotnet_version = util::to_std(first.strip_edges());
    }
  }
  if (project_file.empty())
    return csharp_setup::missing_project_error(dotnet_version);
  dotnet_env::DotnetProbe probe = dotnet_env::probe_current();
  const bool is_dotnet_editor = dotnet_env::is_dotnet_environment(probe);
  const bool assembly_loaded = probe.csharp_script_class;
  godot_autopilot::util::JsonValue inner(godot_autopilot::util::JsonValue::object_tag);
  inner["dotnet_available"] = godot_autopilot::util::JsonValue(true);
  inner["dotnet_version"] = godot_autopilot::util::JsonValue(dotnet_version);
  inner["project_file"] = godot_autopilot::util::JsonValue(project_file);
  inner["is_dotnet_editor"] = godot_autopilot::util::JsonValue(is_dotnet_editor);
  inner["assembly_loaded"] = godot_autopilot::util::JsonValue(assembly_loaded);
  inner["engine_version"] = godot_autopilot::util::JsonValue(
      std::to_string(probe.engine_major) + "." +
      std::to_string(probe.engine_minor));
  inner["mono_feature"] = godot_autopilot::util::JsonValue(probe.mono_feature);
  inner["dotnet_feature"] = godot_autopilot::util::JsonValue(probe.dotnet_feature);
  inner["hint"] = godot_autopilot::util::JsonValue(
      "is_dotnet_editor is determined by CSharpScript class registration (the .NET module registers the class when loaded in Godot 4.x) "
      "and falls back to OS.has_feature(dotnet) (4.4+) or OS.has_feature("
      "mono) (before 4.4) by engine version. Godot 4.x does not register mono/dotnet feature "
      "tags, so feature-name probes are false on most versions. assembly_loaded likewise derives from "
      "the presence of the CSharpScript class, indicating that the .NET module is loaded rather than the project assembly being loaded");
  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = std::move(inner);
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "dotnet_environment completed");
  return r;
}

godot_autopilot::util::JsonValue handle_verify_scene_saved(const godot_autopilot::util::JsonValue &args) {
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "verify_scene_saved called");
  auto *editor = godot::EditorInterface::get_singleton();
  if (!editor) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("EditorInterface not available");
    return e;
  }
  auto *root = editor->get_edited_scene_root();
  if (!root) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("no scene open");
    return e;
  }
  std::string target_path;
  auto *sp = args.Find("scene_path");
  if (sp && sp->IsString() && !sp->GetString().empty()) {
    target_path = sp->GetString();
  } else {
    target_path = util::to_std(root->get_scene_file_path());
  }
  if (target_path.empty()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue(
        "current scene has no file path — save it first (save_editor_scene), "
        "or provide scene_path");
    return e;
  }
  if (!godot::FileAccess::file_exists(godot::String(target_path.c_str()))) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] =
        godot_autopilot::util::JsonValue("scene file not found on disk: " + target_path);
    e["path"] = godot_autopilot::util::JsonValue(target_path);
    return e;
  }
  bool disk_ok = false;
  const std::string text = scene_verify::read_text_file(target_path, disk_ok);
  if (!disk_ok) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] =
        godot_autopilot::util::JsonValue("scene file could not be read: " + target_path);
    e["path"] = godot_autopilot::util::JsonValue(target_path);
    return e;
  }
  const bool want_hash = save_receipt_flag(args, "include_hash");
  const scene_verify::VerifyResult vr =
      scene_verify::compare_tree_with_text(root, text, want_hash);
  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = godot_autopilot::util::JsonValue(vr.match ? "match" : "mismatch");
  r["match"] = godot_autopilot::util::JsonValue(vr.match);
  r["path"] = godot_autopilot::util::JsonValue(target_path);
  r["memory_nodes"] = godot_autopilot::util::JsonValue(vr.memory_nodes);
  r["disk_nodes"] = godot_autopilot::util::JsonValue(vr.disk_nodes);
  r["memory_connections"] = godot_autopilot::util::JsonValue(vr.memory_connections);
  r["disk_connections"] = godot_autopilot::util::JsonValue(vr.disk_connections);
  r["connections_match"] =
      godot_autopilot::util::JsonValue(vr.memory_connections == vr.disk_connections);
  godot_autopilot::util::JsonValue arr(godot_autopilot::util::JsonValue::array_tag);
  for (const std::string &p : vr.missing_paths)
    arr.PushBack(godot_autopilot::util::JsonValue(p));
  r["missing_paths"] = std::move(arr);
  if (vr.missing_truncated)
    r["missing_truncated"] = godot_autopilot::util::JsonValue(true);
  r["inherited_nodes"] = godot_autopilot::util::JsonValue(vr.inherited_nodes);
  r["inherited_connections"] = godot_autopilot::util::JsonValue(vr.inherited_connections);
  if (!vr.inherited_paths.empty()) {
    godot_autopilot::util::JsonValue inherited_arr(godot_autopilot::util::JsonValue::array_tag);
    for (const std::string &p : vr.inherited_paths)
      inherited_arr.PushBack(godot_autopilot::util::JsonValue(p));
    r["inherited_paths"] = std::move(inherited_arr);
  }
  if (vr.inherited_truncated)
    r["inherited_truncated"] = godot_autopilot::util::JsonValue(true);
  if (want_hash && vr.hash_computed) {
    r["memory_hash"] = godot_autopilot::util::JsonValue(hash_hex(vr.memory_hash));
    r["disk_hash"] = godot_autopilot::util::JsonValue(hash_hex(vr.disk_hash));
  }
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "verify_scene_saved completed");
  return r;
}

} // namespace editor_ops
} // namespace godot_autopilot
