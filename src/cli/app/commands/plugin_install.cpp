#include "app/commands/install.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include <version.hpp>

#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "app/commands/lifecycle.hpp"
#include "services/archive/download.hpp"
#include "services/archive/release_asset.hpp"
#include "services/archive/zip.hpp"
#include "spec/parse_options.hpp"
#include "services/skills/asset.hpp"
#include "services/skills/install.hpp"
#include "services/store/cache.hpp"
#include "services/store/registry.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

namespace skills = gda::cli::services::skills;
namespace store = gda::cli::services::store;

constexpr char kGdextensionName[] = "godot-autopilot.gdextension";

bool parse_source(std::string_view text, std::string& out, std::string& error) {
  const std::string value(text);
  if (value.empty() || value == "auto") {
    out = "auto";
    return true;
  }
  if (value == "builtin" || value == "online" || value == "cache" || value == "offline") {
    out = value;
    return true;
  }
  error = "--source must be auto, builtin, cache, or online, got: " + value;
  return false;
}

bool copy_tree(const std::string& from, const std::string& to, std::string& error) {
  if (!gda::cli::platform::fs_make_directories(to, error)) return false;
  std::vector<std::string> entries;
  if (!gda::cli::platform::fs_list_directory(from, entries, error)) return false;
  for (const std::string& entry : entries) {
    const std::string source = gda::cli::platform::path_join(from, entry);
    const std::string target = gda::cli::platform::path_join(to, entry);
    if (gda::cli::platform::fs_is_directory(source)) {
      if (!copy_tree(source, target, error)) return false;
      continue;
    }
    std::string bytes;
    if (!gda::cli::platform::fs_read_file(source, bytes, error)) return false;
    if (!gda::cli::platform::fs_write_file(target, bytes, error)) return false;
  }
  return true;
}

bool find_plugin_source(const std::string& unpacked, std::string& out) {
  const std::vector<std::string> candidates = {
      gda::cli::platform::path_join(gda::cli::platform::path_join(unpacked, "addons"), "godot-autopilot"),
      gda::cli::platform::path_join(unpacked, "godot-autopilot"), unpacked};
  for (const std::string& candidate : candidates) {
    if (gda::cli::platform::fs_exists(gda::cli::platform::path_join(candidate, kGdextensionName))) {
      out = candidate;
      return true;
    }
  }
  return false;
}

struct RunningInstance {
  std::int64_t pid = 0;
};

std::vector<RunningInstance> running_instances(const std::string& cli_home, const std::string& project) {
  std::vector<RunningInstance> running;
  store::RegistryData registry;
  std::string error;
  if (store::registry_load(cli_home, registry, error) != store::RegistryStatus::kOk) return running;
  const std::string key = store::registry_project_key(project);
  for (const store::RegistryEntry& entry : registry.instances) {
    if (entry.pid <= 0) continue;
    if (!entry.project.empty() && store::registry_project_key(entry.project) != key) continue;
    if (!gda::cli::platform::process_is_alive(entry.pid)) continue;
    RunningInstance instance;
    instance.pid = entry.pid;
    running.push_back(instance);
  }
  return running;
}

std::string project_basename(const std::string& project) {
  return gda::cli::platform::path_filename(gda::cli::platform::path_absolute(project));
}

struct CsharpResult {
  std::string status = "skipped";
  std::string reason = "not_requested";
};

CsharpResult configure_csharp_runtime(const std::string& project) {
  CsharpResult result;
  const std::string project_file = gda::cli::platform::path_join(project, "project.godot");
  std::string text;
  std::string error;
  if (!gda::cli::platform::fs_read_file(project_file, text, error)) {
    result.reason = "no_project_godot";
    return result;
  }
  const bool has_csharp = text.find("\"C#\"") != std::string::npos;
  if (!has_csharp) {
    result.reason = "gdscript_project";
    return result;
  }
  const std::string autoload = "GdaCSharpRuntime=\"*res://addons/godot-autopilot/GdaCSharpRuntime.cs\"";
  if (text.find("GdaCSharpRuntime") != std::string::npos) {
    result.status = "already_configured";
    result.reason = "autoload_present";
    return result;
  }
  const std::string marker = "[autoload]";
  const std::size_t position = text.find(marker);
  if (position == std::string::npos) {
    text += "\n[autoload]\n" + autoload + "\n";
  } else {
    const std::size_t line_end = text.find('\n', position);
    const std::size_t insert = line_end == std::string::npos ? text.size() : line_end + 1;
    text.insert(insert, autoload + "\n");
  }
  if (!gda::cli::platform::fs_write_file(project_file, text, error)) {
    result.reason = "write_failed";
    return result;
  }
  result.status = "configured";
  result.reason = "autoload_added";
  return result;
}

}  // namespace

int install_plugin(const CommandContext& context) {
  const spec::OptionsView& options = *context.options;
  std::string project_text;
  const std::string project = options.option_text("project", project_text) && !project_text.empty()
                                  ? gda::cli::platform::path_absolute(project_text)
                                  : context.cwd;

  const std::string cache_root = store::cache_root(context.plugin_root);
  if (!gda::cli::platform::fs_is_directory(cache_root)) {
    const std::string message =
        "ENOENT: no such file or directory, mkdtemp '" +
        gda::cli::platform::path_join(cache_root, "plugin-install-XXXXXX") + "'";
    error_line(message);
    return report_failure(context, "install", message, std::string(), 1, false, false);
  }
  const std::string temp = gda::cli::platform::path_join(
      cache_root, "plugin-install-" + std::to_string(gda::cli::platform::process_current_pid()));
  std::string error;
  gda::cli::platform::fs_remove_tree(temp, error);
  if (!gda::cli::platform::fs_make_directories(temp, error)) {
    return report_failure(context, "install", error, std::string(), 2, false, false);
  }

  std::string source_text;
  options.option_text("sourceText", source_text);
  std::string source;
  if (!parse_source(source_text, source, error)) {
    gda::cli::platform::fs_remove_tree(temp, error);
    return report_failure(context, "install", error, std::string(), 3, false, false);
  }
  const bool offline = options.option_boolean("offline");
  if (offline && (source == "online" || (source == "auto" && !source_text.empty()))) {
    gda::cli::platform::fs_remove_tree(temp, error);
    return report_failure(context, "install", "--offline cannot be combined with --source " + source_text + ".",
                          std::string(), 3, false, false);
  }
  if (offline) source = "cache";

  std::string archive_path;
  std::string origin;
  if (source == "online" || source == "auto") {
    gda::cli::services::archive::ReleaseAsset asset;
    std::string online_error;
    if (gda::cli::services::archive::download_release_asset("addons.zip", GDA_VERSION, temp, asset, online_error)) {
      archive_path = asset.path;
      origin = "online";
    } else if (source == "online") {
      gda::cli::platform::fs_remove_tree(temp, error);
      return report_failure(context, "install", online_error,
                            "Pass --source cache to install from a cached archive.", 2, false, false);
    }
  }
  for (const store::CacheManifest& manifest : store::list_cache_manifests(context.plugin_root)) {
    if (!archive_path.empty()) break;
    if (manifest.artifact != "plugin") continue;
    const std::string asset = gda::cli::platform::path_join(
        gda::cli::platform::path_join(gda::cli::platform::path_join(cache_root, "plugin"), manifest.version),
        manifest.asset);
    if (gda::cli::platform::fs_exists(asset)) {
      archive_path = asset;
      origin = "cache";
    }
  }
  if (archive_path.empty()) {
    gda::cli::platform::fs_remove_tree(temp, error);
    if (source == "cache") {
      return report_failure(context, "install", "no valid cached plugin archive is available.",
                            std::string(), 2, false, false);
    }
    return report_failure(context, "install",
                          "the builtin plugin archive is not embedded in this build.",
                          "Use --source online/cache, or run the release packaging pipeline that embeds "
                          "addons.zip.",
                          2, false, false);
  }

  std::string bytes;
  if (!gda::cli::platform::fs_read_file(archive_path, bytes, error)) {
    gda::cli::platform::fs_remove_tree(temp, error);
    return report_failure(context, "install", error, std::string(), 2, false, false);
  }
  const std::string unpacked = gda::cli::platform::path_join(temp, "unpacked");
  if (!gda::cli::services::archive::extract_zip(bytes, unpacked, error)) {
    gda::cli::platform::fs_remove_tree(temp, error);
    return report_failure(context, "install", error, std::string(), 2, false, false);
  }
  std::string source_dir;
  if (!find_plugin_source(unpacked, source_dir)) {
    gda::cli::platform::fs_remove_tree(temp, error);
    return report_failure(context, "install",
                          "the plugin archive does not contain " + std::string(kGdextensionName) + ".",
                          std::string(), 2, false, false);
  }

  const std::vector<RunningInstance> running = running_instances(context.cli_home, project);
  for (const RunningInstance& instance : running) {
    gda::cli::platform::process_terminate(instance.pid, true);
    int exit_code = 0;
    gda::cli::platform::process_wait_for(instance.pid, 60000, exit_code);
    if (gda::cli::platform::process_is_alive(instance.pid)) {
      gda::cli::platform::fs_remove_tree(temp, error);
      return report_failure(
          context, "install",
          "editor (pid " + std::to_string(instance.pid) +
              ") did not exit after a graceful stop; refusing to replace the plugin while it is running",
          "Close the editor and retry the install.", 2, false, false);
    }
  }

  const std::string target = gda::cli::platform::path_join(
      gda::cli::platform::path_join(project, "addons"), "godot-autopilot");
  const std::string backup =
      target + ".old-" + std::to_string(gda::cli::platform::clock_now_millis());
  const bool had_target = gda::cli::platform::fs_exists(target);
  if (had_target && !gda::cli::platform::fs_rename(target, backup, error)) {
    gda::cli::platform::fs_remove_tree(temp, error);
    return report_failure(context, "install", error, std::string(), 2, false, false);
  }
  if (!gda::cli::platform::fs_make_directories(gda::cli::platform::path_parent(target), error) ||
      !copy_tree(source_dir, target, error)) {
    std::string ignored;
    gda::cli::platform::fs_remove_tree(target, ignored);
    if (had_target) gda::cli::platform::fs_rename(backup, target, ignored);
    gda::cli::platform::fs_remove_tree(temp, ignored);
    return report_failure(context, "install", error, std::string(), 2, false, false);
  }
  if (!gda::cli::platform::fs_exists(gda::cli::platform::path_join(target, kGdextensionName))) {
    std::string ignored;
    gda::cli::platform::fs_remove_tree(target, ignored);
    if (had_target) gda::cli::platform::fs_rename(backup, target, ignored);
    gda::cli::platform::fs_remove_tree(temp, ignored);
    return report_failure(context, "install",
                          "installed plugin is missing " + std::string(kGdextensionName) + ".", std::string(), 2,
                          false, false);
  }
  const std::string project_name = project_basename(project);
  (void)project_name;

  CsharpResult csharp;
  if (options.option_boolean("--with-csharp-runtime") || options.option_boolean("withCsharpRuntime")) {
    csharp = configure_csharp_runtime(project);
  }
  gda::cli::platform::fs_remove_tree(temp, error);

  if (!running.empty()) {
    gda::cli::spec::OptionsView start_options = *context.options;
    gda::cli::spec::OptionValue project_value;
    project_value.name = "project";
    project_value.type = gda::cli::spec::FlagType::kString;
    project_value.text = project;
    start_options.add_keyed("project", project_value);
    CommandContext start_context = context;
    start_context.options = &start_options;
    start_editor(start_context, ChannelFactory(), false);
  }

  JsonValue payload = JsonValue::object();
  payload.set("ok", JsonValue::boolean(true));
  payload.set("artifact", JsonValue::string("plugin"));
  payload.set("version", JsonValue::string(GDA_VERSION));
  payload.set("origin", JsonValue::string(origin));
  payload.set("target", JsonValue::string(target));
  payload.set("backup", had_target ? JsonValue::string(backup) : JsonValue::null_value());
  payload.set("restarted", JsonValue::number(static_cast<double>(running.size())));
  payload.set("csharp_runtime", JsonValue::string(csharp.status));
  payload.set("csharp_runtime_reason", JsonValue::string(csharp.reason));
  payload.set("csharp_runtime_hint",
              csharp.status == "skipped" && csharp.reason != "gdscript_project"
                  ? JsonValue::string("gda call update_autoloads --args '{\"action\":\"add\",\"name\":"
                                      "\"GdaCSharpRuntime\",\"path\":\"res://addons/godot-autopilot/"
                                      "GdaCSharpRuntime.cs\",\"enabled\":true}'")
                  : JsonValue::null_value());
  write_payload(context, std::move(payload), "install", true);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
