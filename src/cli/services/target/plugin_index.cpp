#include "services/target/plugin_index.hpp"

#include <cstddef>
#include <string>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "services/target/probe.hpp"

namespace gda {
namespace cli {
namespace services {
namespace target {
namespace {

using gda::cli::model::JsonValue;

const std::string kDefaultProtocol(kNativeIpcProtocol);
constexpr char kDefaultFraming[] = "length-prefixed-json";
constexpr char kDefaultAuth[] = "token";

const JsonValue* member(const JsonValue& value, std::string_view key) {
  if (!value.is_object()) return nullptr;
  return value.find(key);
}

std::string string_member(const JsonValue& value, std::string_view key, const std::string& fallback) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_string()) return fallback;
  return field->as_string();
}

std::int64_t number_member(const JsonValue& value, std::string_view key, std::int64_t fallback) {
  const JsonValue* field = member(value, key);
  if (field == nullptr) return fallback;
  if (field->is_number()) return static_cast<std::int64_t>(field->as_number());
  if (field->is_string()) {
    const std::string text = field->as_string();
    if (!text.empty()) {
      try {
        return std::stoll(text);
      } catch (...) {
        return fallback;
      }
    }
  }
  return fallback;
}

bool valid_port(std::int64_t value) { return value >= 1 && value <= 65535; }

}  // namespace

std::string plugin_index_root() {
  std::string home;
  if (!gda::cli::platform::env_get_non_empty("GODOT_AUTOPILOT_HOME", home)) {
    home = gda::cli::platform::env_home_directory();
  }
  if (home.empty()) return std::string();
  return gda::cli::platform::path_join(home, ".godot-autopilot");
}

bool parse_plugin_instance_document(std::string_view text, PluginInstanceRecord& out) {
  JsonValue document;
  std::string error;
  if (!gda::cli::model::parse_json(text, document, error)) return false;
  if (!document.is_object()) return false;

  out = PluginInstanceRecord();
  out.instance_id = string_member(document, "instance_id", string_member(document, "id", std::string()));
  const std::int64_t port = number_member(document, "port", -1);
  if (valid_port(port)) out.port = static_cast<int>(port);
  out.pid = number_member(document, "pid", -1);
  out.project_path = string_member(document, "project_path", string_member(document, "project", std::string()));
  out.started_at = number_member(document, "started_at", 0);
  out.version = string_member(document, "version", std::string());

  const JsonValue* endpoints = member(document, "endpoints");
  if (endpoints == nullptr || !endpoints->is_object()) return true;
  const JsonValue* ipc = member(*endpoints, "ipc");
  if (ipc == nullptr || !ipc->is_object()) return true;

  const std::string kind_text = string_member(*ipc, "kind", std::string());
  const std::string path = string_member(*ipc, "path", std::string());
  const std::string host = string_member(*ipc, "host", std::string());
  const std::string name = string_member(*ipc, "name", std::string());
  const std::int64_t endpoint_port = number_member(*ipc, "port", -1);

  session::EndpointKind kind = session::EndpointKind::kUnix;
  if (kind_text == "tcp") {
    kind = session::EndpointKind::kTcp;
  } else if (kind_text == "pipe") {
    kind = session::EndpointKind::kPipe;
  } else if (kind_text.empty()) {
    if (!path.empty()) {
      kind = session::EndpointKind::kUnix;
    } else if (valid_port(endpoint_port)) {
      kind = session::EndpointKind::kTcp;
    }
  }

  if (kind == session::EndpointKind::kUnix && path.empty()) return true;
  if (kind == session::EndpointKind::kTcp && (host.empty() || !valid_port(endpoint_port))) return true;
  if (kind == session::EndpointKind::kPipe && name.empty()) return true;

  PluginEndpointRecord& record = out.ipc;
  record.present = true;
  record.endpoint.kind = kind;
  record.endpoint.path = path;
  record.endpoint.name = name;
  record.endpoint.host = host;
  record.endpoint.port = valid_port(endpoint_port) ? static_cast<std::uint16_t>(endpoint_port) : 0;
  record.endpoint.token = string_member(*ipc, "token", string_member(*ipc, "auth_token", std::string()));
  record.protocol = string_member(*ipc, "protocol", kDefaultProtocol);
  record.framing = string_member(*ipc, "framing", kDefaultFraming);
  record.auth = string_member(*ipc, "auth", kDefaultAuth);
  record.version = static_cast<int>(number_member(*ipc, "version", 1));
  return true;
}

bool read_plugin_instance_index(std::string_view root, std::vector<PluginInstanceRecord>& out) {
  out.clear();
  if (root.empty()) return false;
  const std::string projects = gda::cli::platform::path_join(root, "projects");
  if (!gda::cli::platform::fs_is_directory(projects)) return false;
  std::vector<std::string> project_entries;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(projects, project_entries, error)) return false;
  for (const std::string& project : project_entries) {
    const std::string project_dir = gda::cli::platform::path_join(projects, project);
    if (!gda::cli::platform::fs_is_directory(project_dir)) continue;
    const std::string instances = gda::cli::platform::path_join(project_dir, "instances");
    std::vector<std::string> files;
    if (!gda::cli::platform::fs_list_directory(instances, files, error)) continue;
    for (const std::string& file : files) {
      if (file.size() < 5 || file.compare(file.size() - 5, 5, ".json") != 0) continue;
      std::string text;
      if (!gda::cli::platform::fs_read_file(gda::cli::platform::path_join(instances, file), text, error)) continue;
      PluginInstanceRecord record;
      if (!parse_plugin_instance_document(text, record)) continue;
      out.push_back(record);
    }
  }
  return true;
}

const PluginInstanceRecord* find_plugin_record_by_project(const std::vector<PluginInstanceRecord>& records,
                                                          std::string_view project_path) {
  const std::string key = gda::cli::platform::path_key(project_path);
  std::vector<const PluginInstanceRecord*> matched;
  for (const PluginInstanceRecord& record : records) {
    if (record.project_path.empty()) continue;
    if (gda::cli::platform::path_key(record.project_path) != key) continue;
    matched.push_back(&record);
  }
  if (matched.empty()) return nullptr;
  const PluginInstanceRecord* preferred = nullptr;
  for (const PluginInstanceRecord* record : matched) {
    const int port = record->native_port();
    if (port > 0 && cached_endpoint_alive(port) == true) {
      if (preferred == nullptr || record->started_at > preferred->started_at) preferred = record;
    }
  }
  if (preferred != nullptr) return preferred;
  for (const PluginInstanceRecord* record : matched) {
    if (preferred == nullptr || record->started_at > preferred->started_at) preferred = record;
  }
  return preferred;
}

const PluginInstanceRecord* find_plugin_record_by_port(const std::vector<PluginInstanceRecord>& records,
                                                       int port) {
  std::vector<const PluginInstanceRecord*> matched;
  for (const PluginInstanceRecord& record : records) {
    const bool port_match = record.port == port || (record.ipc.present && record.ipc.endpoint.port == port);
    if (port_match) matched.push_back(&record);
  }
  if (matched.empty()) return nullptr;
  const PluginInstanceRecord* preferred = nullptr;
  for (const PluginInstanceRecord* record : matched) {
    if (cached_endpoint_alive(port) == true) {
      if (preferred == nullptr || record->started_at > preferred->started_at) preferred = record;
    }
  }
  if (preferred != nullptr) return preferred;
  for (const PluginInstanceRecord* record : matched) {
    if (preferred == nullptr || record->started_at > preferred->started_at) preferred = record;
  }
  return preferred;
}

}  // namespace target
}  // namespace services
}  // namespace cli
}  // namespace gda
