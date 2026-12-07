#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace services {
namespace store {

struct TaskRecord {
  std::string task_id;
  std::string tool;
  std::string args_hash;
  std::string started_at;
  int port = 0;
  std::string instance_id;
  std::string status;
};

struct TaskEntry {
  TaskRecord record;
  std::string file;
};

std::string tasks_dir(const std::string& plugin_root);
std::string args_hash(const model::JsonValue& args);
std::string safe_task_file_name(std::string_view task_id);
bool record_task(const std::string& plugin_root, const TaskRecord& record, std::string& error);
std::vector<TaskEntry> list_tasks(const std::string& plugin_root);
bool remove_task(const std::string& plugin_root, std::string_view task_id);
bool is_terminal_status(std::string_view status);

}  // namespace store
}  // namespace services
}  // namespace cli
}  // namespace gda
