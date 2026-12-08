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

struct RegistryEntry {
  std::string id;
  std::string project;
  std::string project_path;
  std::string started_at;
  std::string godot;
  std::string log;
  int port = 0;
  int instance_port = 0;
  std::int64_t pid = 0;
  bool headless = false;
  bool api_available = false;
  model::JsonValue raw = model::JsonValue::object();
};

struct RegistryData {
  int version = 1;
  std::vector<RegistryEntry> instances;
  model::JsonValue raw = model::JsonValue::object();
};

enum class RegistryStatus { kOk, kBusy, kError };

std::string registry_path(const std::string& cli_home);
std::string registry_lock_path(const std::string& cli_home);

RegistryStatus registry_load(const std::string& cli_home, RegistryData& data, std::string& error);
RegistryStatus registry_save(const std::string& cli_home, RegistryData& data, std::string& error);
bool registry_find_by_id(const std::string& cli_home, std::string_view id, RegistryEntry& out);
bool registry_find_live_by_project(const std::string& cli_home, std::string_view project, RegistryEntry& out);
std::string registry_project_key(std::string_view path);

}  // namespace store
}  // namespace services
}  // namespace cli
}  // namespace gda
