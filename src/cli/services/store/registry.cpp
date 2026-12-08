#include "services/store/registry.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/lock.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"

namespace gda {
namespace cli {
namespace services {
namespace store {
namespace {

using gda::cli::model::JsonValue;

constexpr char kRegistryFileName[] = "cli-instances.json";
constexpr char kLockFileName[] = "instances.lock";
constexpr std::int64_t kLockTimeoutMillis = 2000;
constexpr std::int64_t kLockStaleMillis = 10000;

const JsonValue* member(const JsonValue& value, std::string_view key) {
  if (!value.is_object()) return nullptr;
  return value.find(key);
}

std::string string_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

double number_member(const JsonValue& value, std::string_view key, double fallback) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_number()) return fallback;
  return field->as_number();
}

bool bool_member(const JsonValue& value, std::string_view key, bool fallback) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_boolean()) return fallback;
  return field->as_boolean();
}

void normalize(RegistryEntry& entry) {
  if (entry.project_path.empty()) entry.project_path = entry.project;
  if (entry.instance_port <= 0) entry.instance_port = entry.port;
}

RegistryEntry parse_entry(const JsonValue& value) {
  RegistryEntry entry;
  entry.raw = value;
  entry.id = string_member(value, "id");
  entry.project = string_member(value, "project");
  entry.project_path = string_member(value, "projectPath");
  entry.started_at = string_member(value, "startedAt");
  entry.godot = string_member(value, "godot");
  entry.log = string_member(value, "log");
  entry.port = static_cast<int>(number_member(value, "port", 0));
  entry.instance_port = static_cast<int>(number_member(value, "instancePort", 0));
  entry.pid = static_cast<std::int64_t>(number_member(value, "pid", 0));
  entry.headless = bool_member(value, "headless", false);
  entry.api_available = bool_member(value, "apiAvailable", false);
  normalize(entry);
  return entry;
}

void write_entry_fields(RegistryEntry& entry) {
  JsonValue& raw = entry.raw;
  raw.set("id", JsonValue::string(entry.id));
  raw.set("project", JsonValue::string(entry.project));
  raw.set("port", JsonValue::number(entry.port));
  raw.set("pid", JsonValue::number(static_cast<double>(entry.pid)));
  raw.set("startedAt", JsonValue::string(entry.started_at));
  raw.set("headless", JsonValue::boolean(entry.headless));
  raw.set("godot", JsonValue::string(entry.godot));
  raw.set("log", JsonValue::string(entry.log));
  raw.set("projectPath", JsonValue::string(entry.project_path));
  raw.set("instancePort", JsonValue::number(entry.instance_port));
  raw.set("apiAvailable", JsonValue::boolean(entry.api_available));
}

void remove_orphan_temp_files(const std::string& cli_home) {
  std::vector<std::string> files;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(cli_home, files, error)) return;
  const std::string prefix = std::string(kRegistryFileName) + ".";
  for (const std::string& name : files) {
    if (name.size() <= prefix.size() + 4) continue;
    if (name.compare(0, prefix.size(), prefix) != 0) continue;
    if (name.compare(name.size() - 4, 4, ".tmp") != 0) continue;
    const std::string pid_text = name.substr(prefix.size(), name.size() - prefix.size() - 4);
    if (pid_text.empty() || pid_text.find_first_not_of("0123456789") != std::string::npos) continue;
    const std::int64_t pid = std::stoll(pid_text);
    if (gda::cli::platform::process_is_alive(pid)) continue;
    gda::cli::platform::fs_remove_file(gda::cli::platform::path_join(cli_home, name), error);
  }
}

RegistryStatus read_document(const std::string& cli_home, RegistryData& data, std::string& error) {
  error.clear();
  data = RegistryData();
  data.raw = JsonValue::object();
  const std::string file = registry_path(cli_home);
  std::string text;
  std::string read_error;
  if (!gda::cli::platform::fs_read_file(file, text, read_error)) {
    return RegistryStatus::kOk;
  }
  JsonValue document;
  std::string parse_error;
  if (!gda::cli::model::parse_json(text, document, parse_error) || !document.is_object()) {
    error = "cannot parse " + file;
    return RegistryStatus::kError;
  }
  const JsonValue* instances = document.find("instances");
  if (instances == nullptr || !instances->is_array()) {
    error = "cannot parse " + file;
    return RegistryStatus::kError;
  }
  data.raw = document;
  const JsonValue* version = document.find("version");
  data.version = version != nullptr && version->is_number() ? static_cast<int>(version->as_number()) : 1;
  for (const JsonValue& item : instances->items()) {
    if (!item.is_object()) continue;
    data.instances.push_back(parse_entry(item));
  }
  return RegistryStatus::kOk;
}

RegistryStatus write_document(const std::string& cli_home, RegistryData& data, std::string& error) {
  error.clear();
  if (!gda::cli::platform::fs_make_directories(cli_home, error)) return RegistryStatus::kError;
  JsonValue document = data.raw.is_object() ? data.raw : JsonValue::object();
  document.set("version", JsonValue::number(data.version));
  JsonValue array = JsonValue::array();
  for (RegistryEntry& entry : data.instances) {
    write_entry_fields(entry);
    array.push(entry.raw);
  }
  document.set("instances", std::move(array));
  data.raw = document;
  const std::string file = registry_path(cli_home);
  const std::string temp = file + "." + std::to_string(gda::cli::platform::process_current_pid()) + ".tmp";
  if (!gda::cli::platform::fs_write_file(temp, document.dump_pretty(), error)) return RegistryStatus::kError;
  if (!gda::cli::platform::fs_replace_file(temp, file, error)) return RegistryStatus::kError;
  return RegistryStatus::kOk;
}

}  // namespace

std::string registry_path(const std::string& cli_home) {
  return gda::cli::platform::path_join(cli_home, kRegistryFileName);
}

std::string registry_lock_path(const std::string& cli_home) {
  return gda::cli::platform::path_join(cli_home, kLockFileName);
}

std::string registry_project_key(std::string_view path) {
  return gda::cli::platform::path_key(gda::cli::platform::path_absolute(path));
}

RegistryStatus registry_load(const std::string& cli_home, RegistryData& data, std::string& error) {
  remove_orphan_temp_files(cli_home);
  const gda::cli::platform::LockAttempt lock =
      gda::cli::platform::lock_acquire(registry_lock_path(cli_home), kLockTimeoutMillis, kLockStaleMillis);
  if (lock.outcome == gda::cli::platform::LockOutcome::Busy) {
    error = "registry lock busy";
    return RegistryStatus::kBusy;
  }
  if (lock.outcome == gda::cli::platform::LockOutcome::Failed) {
    error = lock.error.empty() ? std::string("registry lock failed") : lock.error;
    return RegistryStatus::kError;
  }
  const RegistryStatus status = read_document(cli_home, data, error);
  gda::cli::platform::lock_release(registry_lock_path(cli_home));
  if (status != RegistryStatus::kOk) return status;

  std::vector<RegistryEntry> alive;
  for (RegistryEntry& entry : data.instances) {
    if (entry.pid > 0 && !gda::cli::platform::process_is_alive(entry.pid)) continue;
    alive.push_back(entry);
  }
  if (alive.size() != data.instances.size()) {
    data.instances = alive;
    const RegistryStatus rewrite = registry_save(cli_home, data, error);
    if (rewrite != RegistryStatus::kOk) return rewrite;
  }
  return RegistryStatus::kOk;
}

RegistryStatus registry_save(const std::string& cli_home, RegistryData& data, std::string& error) {
  if (!gda::cli::platform::fs_make_directories(cli_home, error)) return RegistryStatus::kError;
  const gda::cli::platform::LockAttempt lock =
      gda::cli::platform::lock_acquire(registry_lock_path(cli_home), kLockTimeoutMillis, kLockStaleMillis);
  if (lock.outcome == gda::cli::platform::LockOutcome::Busy) {
    error = "registry lock busy";
    return RegistryStatus::kBusy;
  }
  if (lock.outcome == gda::cli::platform::LockOutcome::Failed) {
    error = lock.error.empty() ? std::string("registry lock failed") : lock.error;
    return RegistryStatus::kError;
  }
  const RegistryStatus status = write_document(cli_home, data, error);
  gda::cli::platform::lock_release(registry_lock_path(cli_home));
  return status;
}

bool registry_find_by_id(const std::string& cli_home, std::string_view id, RegistryEntry& out) {
  RegistryData data;
  std::string error;
  if (registry_load(cli_home, data, error) != RegistryStatus::kOk) return false;
  for (const RegistryEntry& entry : data.instances) {
    if (entry.id != id) continue;
    out = entry;
    return true;
  }
  return false;
}

bool registry_find_live_by_project(const std::string& cli_home, std::string_view project, RegistryEntry& out) {
  RegistryData data;
  std::string error;
  if (registry_load(cli_home, data, error) != RegistryStatus::kOk) return false;
  const std::string key = registry_project_key(project);
  for (const RegistryEntry& entry : data.instances) {
    if (entry.project.empty()) continue;
    if (registry_project_key(entry.project) != key) continue;
    if (entry.pid > 0 && !gda::cli::platform::process_is_alive(entry.pid)) continue;
    out = entry;
    return true;
  }
  return false;
}

}  // namespace store
}  // namespace services
}  // namespace cli
}  // namespace gda
