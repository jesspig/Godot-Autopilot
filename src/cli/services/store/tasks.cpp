#include "services/store/tasks.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/crypto/sha256.hpp"

namespace gda {
namespace cli {
namespace services {
namespace store {
namespace {

using gda::cli::model::JsonValue;

const JsonValue* member(const JsonValue& value, std::string_view key) {
  if (!value.is_object()) return nullptr;
  return value.find(key);
}

std::string string_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

double number_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_number()) return 0.0;
  return field->as_number();
}

bool safe_task_id(std::string_view task_id) {
  if (task_id.empty() || task_id.size() > 128) return false;
  for (const char ch : task_id) {
    const bool allowed = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
                         ch == '_' || ch == '-';
    if (!allowed) return false;
  }
  return true;
}

JsonValue record_json(const TaskRecord& record) {
  JsonValue value = JsonValue::object();
  value.set("task_id", JsonValue::string(record.task_id));
  value.set("tool", JsonValue::string(record.tool));
  value.set("args_hash", JsonValue::string(record.args_hash));
  value.set("started_at", JsonValue::string(record.started_at));
  value.set("port", JsonValue::number(record.port));
  value.set("instance_id", JsonValue::string(record.instance_id));
  value.set("status", JsonValue::string(record.status));
  return value;
}

}  // namespace

std::string tasks_dir(const std::string& plugin_root) {
  return gda::cli::platform::path_join(plugin_root, "tasks");
}

std::string args_hash(const JsonValue& args) {
  return gda::cli::services::crypto::sha256_hex(args.dump_compact()).substr(0, 16);
}

std::string safe_task_file_name(std::string_view task_id) {
  if (safe_task_id(task_id)) return std::string(task_id) + ".json";
  return gda::cli::services::crypto::sha256_hex(task_id).substr(0, 32) + ".json";
}

bool record_task(const std::string& plugin_root, const TaskRecord& record, std::string& error) {
  const std::string directory = tasks_dir(plugin_root);
  if (!gda::cli::platform::fs_make_directories(directory, error)) return false;
  const std::string target = gda::cli::platform::path_join(directory, safe_task_file_name(record.task_id));
  std::string text = record_json(record).dump_pretty();
  text.push_back('\n');
  const std::string temp = target + "." + std::to_string(gda::cli::platform::process_current_pid()) + ".tmp";
  if (!gda::cli::platform::fs_write_file(temp, text, error)) return false;
  return gda::cli::platform::fs_replace_file(temp, target, error);
}

std::vector<TaskEntry> list_tasks(const std::string& plugin_root) {
  std::vector<TaskEntry> entries;
  const std::string directory = tasks_dir(plugin_root);
  std::vector<std::string> files;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(directory, files, error)) return entries;
  for (const std::string& name : files) {
    if (name.size() < 5 || name.compare(name.size() - 5, 5, ".json") != 0) continue;
    const std::string file = gda::cli::platform::path_join(directory, name);
    std::string text;
    if (!gda::cli::platform::fs_read_file(file, text, error)) continue;
    JsonValue parsed;
    std::string parse_error;
    if (!gda::cli::model::parse_json(text, parsed, parse_error) || !parsed.is_object()) continue;
    TaskEntry entry;
    entry.file = file;
    entry.record.task_id = string_member(parsed, "task_id");
    entry.record.tool = string_member(parsed, "tool");
    if (entry.record.task_id.empty() || entry.record.tool.empty()) continue;
    entry.record.args_hash = string_member(parsed, "args_hash");
    entry.record.started_at = string_member(parsed, "started_at");
    entry.record.port = static_cast<int>(number_member(parsed, "port"));
    entry.record.instance_id = string_member(parsed, "instance_id");
    entry.record.status = string_member(parsed, "status");
    entries.push_back(entry);
  }
  std::sort(entries.begin(), entries.end(), [](const TaskEntry& left, const TaskEntry& right) {
    return left.record.started_at > right.record.started_at;
  });
  return entries;
}

bool remove_task(const std::string& plugin_root, std::string_view task_id) {
  std::string error;
  const std::string target = gda::cli::platform::path_join(tasks_dir(plugin_root), safe_task_file_name(task_id));
  return gda::cli::platform::fs_remove_file(target, error);
}

bool is_terminal_status(std::string_view status) {
  return status == "completed" || status == "failed" || status == "cancelled";
}

}  // namespace store
}  // namespace services
}  // namespace cli
}  // namespace gda
