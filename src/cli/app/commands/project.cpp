#include "app/commands/project.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/target/plugin_index.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

constexpr char kEmptyProjectsNote[] =
    "no projects found under the plugin root; open a Godot project with the plugin enabled once, then retry.";

std::int64_t newest_mtime(const std::string& directory) {
  std::vector<std::string> entries;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(directory, entries, error)) return 0;
  std::int64_t newest = 0;
  for (const std::string& entry : entries) {
    const std::string full = gda::cli::platform::path_join(directory, entry);
    if (gda::cli::platform::fs_is_directory(full)) {
      const std::int64_t nested = newest_mtime(full);
      if (nested > newest) newest = nested;
      continue;
    }
    std::int64_t modified = 0;
    if (gda::cli::platform::fs_file_mtime_millis(full, modified) && modified > newest) newest = modified;
  }
  return newest;
}

std::string base_name(const std::string& path) { return gda::cli::platform::path_filename(path); }

}  // namespace

void project_list_summaries(const std::string& plugin_root, std::vector<ProjectSummary>& out) {
  out.clear();
  if (plugin_root.empty()) return;
  const std::string projects_root = gda::cli::platform::path_join(plugin_root, "projects");
  std::vector<std::string> entries;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(projects_root, entries, error)) return;
  for (const std::string& entry : entries) {
    const std::string dir = gda::cli::platform::path_join(projects_root, entry);
    if (!gda::cli::platform::fs_is_directory(dir)) continue;
    const std::size_t dash = entry.rfind('-');
    const std::string hash = dash == std::string::npos ? std::string() : entry.substr(dash + 1);
    const std::string dir_name = dash == std::string::npos ? entry : entry.substr(0, dash);
    std::vector<target::PluginInstanceRecord> records;
    const std::string instances = gda::cli::platform::path_join(dir, "instances");
    std::vector<std::string> files;
    if (gda::cli::platform::fs_list_directory(instances, files, error)) {
      for (const std::string& file : files) {
        if (file.size() < 5 || file.compare(file.size() - 5, 5, ".json") != 0) continue;
        std::string text;
        if (!gda::cli::platform::fs_read_file(gda::cli::platform::path_join(instances, file), text, error)) continue;
        target::PluginInstanceRecord record;
        if (!target::parse_plugin_instance_document(text, record)) continue;
        records.push_back(record);
      }
    }
    std::string project_path;
    for (const target::PluginInstanceRecord& record : records) {
      if (!record.project_path.empty()) {
        project_path = record.project_path;
        break;
      }
    }
    std::int64_t newest_start = 0;
    bool live = false;
    for (const target::PluginInstanceRecord& record : records) {
      if (record.started_at > newest_start) newest_start = record.started_at;
      if (record.pid > 0 && gda::cli::platform::process_is_alive(record.pid)) live = true;
    }
    const std::int64_t file_mtime = newest_mtime(dir);
    const std::int64_t last = std::max(newest_start, file_mtime);
    ProjectSummary summary;
    summary.name = project_path.empty() ? dir_name : base_name(gda::cli::platform::path_absolute(project_path));
    summary.path = project_path.empty() ? std::string() : gda::cli::platform::path_absolute(project_path);
    summary.hash = hash;
    summary.instances = static_cast<std::int64_t>(records.size());
    summary.last_active = last > 0 ? gda::cli::platform::clock_format_iso_millis(last) : std::string();
    summary.live = live;
    out.push_back(summary);
  }
  std::sort(out.begin(), out.end(), [](const ProjectSummary& left, const ProjectSummary& right) {
    return left.name < right.name;
  });
}

int project_list(const CommandContext& context) {
  std::vector<ProjectSummary> projects;
  project_list_summaries(context.plugin_root, projects);
  JsonValue payload = JsonValue::array();
  for (const ProjectSummary& project : projects) {
    JsonValue entry = JsonValue::object();
    entry.set("name", JsonValue::string(project.name));
    entry.set("path", JsonValue::string(project.path));
    entry.set("hash", JsonValue::string(project.hash));
    entry.set("instances", JsonValue::number(static_cast<double>(project.instances)));
    entry.set("lastActive", JsonValue::string(project.last_active));
    entry.set("live", JsonValue::boolean(project.live));
    payload.push(std::move(entry));
  }
  const bool empty = projects.empty();
  write_payload(context, std::move(payload), "project.list", true);
  if (empty) error_line(kEmptyProjectsNote);
  return 0;
}

int project_info(const CommandContext& context, const std::string& key) {
  std::vector<ProjectSummary> projects;
  project_list_summaries(context.plugin_root, projects);
  const ProjectSummary* found = nullptr;
  for (const ProjectSummary& project : projects) {
    if (project.hash == key || project.path == key) {
      found = &project;
      break;
    }
  }
  if (found == nullptr) {
    write_payload(context, JsonValue::null_value(), "project.info", true);
    return 0;
  }
  JsonValue entry = JsonValue::object();
  entry.set("name", JsonValue::string(found->name));
  entry.set("path", JsonValue::string(found->path));
  entry.set("hash", JsonValue::string(found->hash));
  entry.set("instances", JsonValue::number(static_cast<double>(found->instances)));
  entry.set("lastActive", JsonValue::string(found->last_active));
  entry.set("live", JsonValue::boolean(found->live));
  write_payload(context, std::move(entry), "project.info", true);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
