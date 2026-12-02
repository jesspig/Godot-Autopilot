#include "core/storage/instance_registry.hpp"

#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "core/observability/log_system.hpp"
#include "core/path_util.hpp"
#include "core/storage/project_store.hpp"

namespace godot_autopilot {

namespace {

constexpr const char *kRegistryProjectsDirName = "projects";
constexpr const char *kRegistryInstancesDirName = "instances";
constexpr const char *kRegistryJsonSuffix = ".json";

std::string registry_instance_file_name(const std::string &instance_id) {
  return sanitize_path_component(instance_id) + kRegistryJsonSuffix;
}

bool write_registry_file(const std::string &path, const std::string &content) {
  if (!write_file_atomically(path, content)) {
    LogSystem::instance().log(LogLevel::Error, LogCategory::System,
                               "Instance registry write failed: " + path);
    return false;
  }
#ifndef _WIN32
  if (::chmod(to_fs_path(path).c_str(), S_IRUSR | S_IWUSR) != 0) {
    LogSystem::instance().log(
        LogLevel::Warning, LogCategory::System,
        "Instance registry permission hardening failed: " + path);
  }
#endif
  return true;
}

bool read_registry_file(const std::string &path, std::string &content) {
  std::ifstream in(to_fs_path(path), std::ios::binary);
  if (!in) {
    return false;
  }
  std::ostringstream buffer;
  buffer << in.rdbuf();
  content = buffer.str();
  return true;
}

bool read_registry_endpoint(const godot_autopilot::util::JsonValue &doc, EndpointEntry &out) {
  const godot_autopilot::util::JsonValue *host = doc.Find("host");
  const godot_autopilot::util::JsonValue *port = doc.Find("port");
  const godot_autopilot::util::JsonValue *path = doc.Find("path");
  const godot_autopilot::util::JsonValue *protocol = doc.Find("protocol");
  const godot_autopilot::util::JsonValue *auth = doc.Find("auth");
  if (host == nullptr || !host->IsString()) {
    return false;
  }
  if (port == nullptr || !port->IsInt()) {
    return false;
  }
  if (path == nullptr || !path->IsString()) {
    return false;
  }
  if (protocol == nullptr || !protocol->IsString()) {
    return false;
  }
  if (auth == nullptr || !auth->IsString()) {
    return false;
  }
  out.host = host->GetString();
  out.port = static_cast<int>(port->GetInt());
  out.path = path->GetString();
  out.protocol = protocol->GetString();
  out.auth = auth->GetString();
  return true;
}

godot_autopilot::util::JsonValue registry_endpoint_to_json(const EndpointEntry &entry) {
  godot_autopilot::util::JsonValue::Object doc;
  doc["host"] = entry.host;
  doc["port"] = static_cast<int64_t>(entry.port);
  doc["path"] = entry.path;
  doc["protocol"] = entry.protocol;
  doc["auth"] = entry.auth;
  return godot_autopilot::util::JsonValue(std::move(doc));
}

godot_autopilot::util::JsonValue registry_ipc_endpoint_to_json(const IpcEndpointEntry &entry) {
  godot_autopilot::util::JsonValue::Object doc;
  doc["kind"] = entry.kind;
  if (!entry.path.empty()) {
    doc["path"] = entry.path;
  }
  if (!entry.name.empty()) {
    doc["name"] = entry.name;
  }
  if (!entry.host.empty()) {
    doc["host"] = entry.host;
  }
  if (entry.port > 0) {
    doc["port"] = static_cast<int64_t>(entry.port);
  }
  doc["token"] = entry.token;
  doc["protocol"] = entry.protocol;
  doc["framing"] = entry.framing;
  doc["auth"] = entry.auth;
  doc["version"] = static_cast<int64_t>(entry.version);
  if (entry.dev != 0) {
    doc["dev"] = static_cast<int64_t>(entry.dev);
  }
  if (entry.ino != 0) {
    doc["ino"] = static_cast<int64_t>(entry.ino);
  }
  if (entry.pid > 0) {
    doc["pid"] = static_cast<int64_t>(entry.pid);
  }
  if (entry.created_at > 0) {
    doc["created_at"] = static_cast<int64_t>(entry.created_at);
  }
  return godot_autopilot::util::JsonValue(std::move(doc));
}

bool read_registry_ipc_endpoint(const godot_autopilot::util::JsonValue &doc,
                                IpcEndpointEntry &out) {
  const godot_autopilot::util::JsonValue *kind = doc.Find("kind");
  const godot_autopilot::util::JsonValue *path = doc.Find("path");
  const godot_autopilot::util::JsonValue *name = doc.Find("name");
  const godot_autopilot::util::JsonValue *host = doc.Find("host");
  const godot_autopilot::util::JsonValue *port = doc.Find("port");
  const godot_autopilot::util::JsonValue *token = doc.Find("token");
  const godot_autopilot::util::JsonValue *protocol = doc.Find("protocol");
  const godot_autopilot::util::JsonValue *framing = doc.Find("framing");
  const godot_autopilot::util::JsonValue *auth = doc.Find("auth");
  const godot_autopilot::util::JsonValue *version = doc.Find("version");
  const godot_autopilot::util::JsonValue *dev = doc.Find("dev");
  const godot_autopilot::util::JsonValue *ino = doc.Find("ino");
  const godot_autopilot::util::JsonValue *owner_pid = doc.Find("pid");
  const godot_autopilot::util::JsonValue *created_at = doc.Find("created_at");
  const std::string kind_text =
      kind != nullptr && kind->IsString() ? kind->GetString() : "unix";
  if (kind_text == "unix") {
    if (path == nullptr || !path->IsString() || path->GetString().empty()) {
      return false;
    }
    out.path = path->GetString();
  } else if (kind_text == "tcp" || kind_text == "pipe") {
    if (kind_text == "tcp") {
      if (host == nullptr || !host->IsString() || port == nullptr ||
          !port->IsInt() || port->GetInt() <= 0 || port->GetInt() > 65535) {
        return false;
      }
      out.host = host->GetString();
      out.port = static_cast<int>(port->GetInt());
    } else {
      if (name == nullptr || !name->IsString() || name->GetString().empty()) {
        return false;
      }
      out.name = name->GetString();
    }
  } else {
    return false;
  }
  out.kind = kind_text;
  out.token = token != nullptr && token->IsString() ? token->GetString() : "";
  out.protocol = protocol != nullptr && protocol->IsString()
                     ? protocol->GetString()
                     : "gcp-native";
  out.framing = framing != nullptr && framing->IsString()
                    ? framing->GetString()
                    : "length-prefixed-json";
  out.auth = auth != nullptr && auth->IsString() ? auth->GetString() : "token";
  out.version = version != nullptr && version->IsInt()
                    ? static_cast<int>(version->GetInt())
                    : 1;
  if (dev != nullptr && dev->IsInt() && dev->GetInt() >= 0) {
    out.dev = static_cast<std::uint64_t>(dev->GetInt());
  }
  if (ino != nullptr && ino->IsInt() && ino->GetInt() >= 0) {
    out.ino = static_cast<std::uint64_t>(ino->GetInt());
  }
  if (owner_pid != nullptr && owner_pid->IsInt()) {
    out.pid = static_cast<int>(owner_pid->GetInt());
  }
  if (created_at != nullptr && created_at->IsInt()) {
    out.created_at = created_at->GetInt();
  }
  out.present = true;
  return true;
}

std::vector<std::string> registry_instance_file_paths(const std::string &root) {
  std::vector<std::string> paths;
  const std::string projects_dir = join_path(root, kRegistryProjectsDirName);
  std::error_code ec;
  std::filesystem::directory_iterator projects(to_fs_path(projects_dir), ec);
  if (ec) {
    return paths;
  }
  for (const std::filesystem::directory_entry &project : projects) {
    std::error_code project_ec;
    if (!project.is_directory(project_ec) || project_ec) {
      continue;
    }
    const std::string instances_dir =
        join_path(normalize_path_separators(project.path().u8string()),
                  kRegistryInstancesDirName);
    std::error_code instance_ec;
    std::filesystem::directory_iterator instances(to_fs_path(instances_dir),
                                                  instance_ec);
    if (instance_ec) {
      continue;
    }
    for (const std::filesystem::directory_entry &entry : instances) {
      std::error_code entry_ec;
      if (!entry.is_regular_file(entry_ec) || entry_ec) {
        continue;
      }
      const std::string path = entry.path().u8string();
      if (path.size() < 5 ||
          path.compare(path.size() - 5, 5, kRegistryJsonSuffix) != 0) {
        continue;
      }
      paths.push_back(path);
    }
  }
  return paths;
}

} // namespace

godot_autopilot::util::JsonValue record_to_json(const InstanceRecord &record) {
  godot_autopilot::util::JsonValue::Object endpoints;
  if (!record.endpoints.mcp.path.empty()) {
    endpoints["mcp"] = registry_endpoint_to_json(record.endpoints.mcp);
  }
  if (!record.endpoints.api.path.empty()) {
    endpoints["api"] = registry_endpoint_to_json(record.endpoints.api);
  }
  if (record.endpoints.ipc.present) {
    endpoints["ipc"] = registry_ipc_endpoint_to_json(record.endpoints.ipc);
  }

  godot_autopilot::util::JsonValue::Object doc;
  doc["instance_id"] = record.instance_id;
  doc["pid"] = static_cast<int64_t>(record.pid);
  doc["project_path"] = record.project_path;
  doc["endpoints"] = godot_autopilot::util::JsonValue(std::move(endpoints));
  doc["gda_home"] = record.gda_home;
  doc["started_at"] = static_cast<int64_t>(record.started_at);
  doc["version"] = record.version;
  return godot_autopilot::util::JsonValue(std::move(doc));
}

bool record_from_json(const godot_autopilot::util::JsonValue &doc, InstanceRecord &out) {
  if (!doc.IsObject()) {
    return false;
  }
  const godot_autopilot::util::JsonValue *instance_id = doc.Find("instance_id");
  const godot_autopilot::util::JsonValue *port = doc.Find("port");
  const godot_autopilot::util::JsonValue *pid = doc.Find("pid");
  const godot_autopilot::util::JsonValue *project_path = doc.Find("project_path");
  const godot_autopilot::util::JsonValue *endpoints = doc.Find("endpoints");
  const godot_autopilot::util::JsonValue *gda_home = doc.Find("gda_home");
  const godot_autopilot::util::JsonValue *started_at = doc.Find("started_at");
  const godot_autopilot::util::JsonValue *version = doc.Find("version");
  const godot_autopilot::util::JsonValue *port_source = doc.Find("port_source");
  if (instance_id == nullptr || !instance_id->IsString()) {
    return false;
  }
  if (port != nullptr && !port->IsInt()) {
    return false;
  }
  if (pid == nullptr || !pid->IsInt()) {
    return false;
  }
  if (project_path == nullptr || !project_path->IsString()) {
    return false;
  }
  if (endpoints == nullptr || !endpoints->IsObject()) {
    return false;
  }
  if (gda_home == nullptr || !gda_home->IsString()) {
    return false;
  }
  if (started_at == nullptr || !started_at->IsInt()) {
    return false;
  }
  if (version == nullptr || !version->IsString()) {
    return false;
  }
  const godot_autopilot::util::JsonValue *mcp_endpoint = endpoints->Find("mcp");
  const godot_autopilot::util::JsonValue *api_endpoint = endpoints->Find("api");
  if (mcp_endpoint != nullptr && !mcp_endpoint->IsObject()) {
    return false;
  }
  if (api_endpoint != nullptr && !api_endpoint->IsObject()) {
    return false;
  }

  InstanceRecord parsed;
  parsed.instance_id = instance_id->GetString();
  if (port != nullptr && port->IsInt()) {
    parsed.port = static_cast<int>(port->GetInt());
  }
  parsed.pid = static_cast<int>(pid->GetInt());
  parsed.project_path = project_path->GetString();
  parsed.gda_home = gda_home->GetString();
  parsed.started_at = started_at->GetInt();
  parsed.version = version->GetString();
  if (port_source != nullptr && port_source->IsString()) {
    parsed.port_source = port_source->GetString();
  }
  if (mcp_endpoint != nullptr &&
      !read_registry_endpoint(*mcp_endpoint, parsed.endpoints.mcp)) {
    return false;
  }
  if (api_endpoint != nullptr && !read_registry_endpoint(*api_endpoint, parsed.endpoints.api)) {
    return false;
  }
  const godot_autopilot::util::JsonValue *ipc_endpoint = endpoints->Find("ipc");
  if (ipc_endpoint == nullptr || !ipc_endpoint->IsObject()) {
    return false;
  }
  if (!read_registry_ipc_endpoint(*ipc_endpoint, parsed.endpoints.ipc)) {
    return false;
  }
  out = std::move(parsed);
  return true;
}

bool record_from_json_text(const std::string &json_text, InstanceRecord &out) {
  godot_autopilot::util::JsonValue doc;
  try {
    doc = godot_autopilot::util::JsonValue::Parse(json_text);
  } catch (const std::exception &) {
    return false;
  } catch (...) {
    return false;
  }
  return record_from_json(doc, out);
}

bool InstanceRegistry::write(const InstanceRecord &record) {
  const std::string dir = ProjectStore::instance_dir(record.project_path);
  if (dir.empty()) {
    LogSystem::instance().log(LogLevel::Error, LogCategory::System,
                               "Instance registry write rejected: GDA home "
                               "directory is unresolved");
    return false;
  }
  if (record.instance_id.empty()) {
    LogSystem::instance().log(LogLevel::Error, LogCategory::System,
                               "Instance registry write rejected: empty "
                               "instance id");
    return false;
  }
  std::error_code ec;
  std::filesystem::create_directories(to_fs_path(dir), ec);
  if (ec) {
    LogSystem::instance().log(
        LogLevel::Error, LogCategory::System,
        "Instance registry directory creation failed: " + dir);
    return false;
  }
  const std::string path =
      join_path(dir, registry_instance_file_name(record.instance_id));
  if (!write_registry_file(path, record_to_json(record).Dump(2))) {
    return false;
  }
  return update_global_index();
}

bool InstanceRegistry::remove(const std::string &instance_id) {
  if (instance_id.empty()) {
    return false;
  }
  const std::string root = ProjectStore::root_dir();
  if (root.empty()) {
    return false;
  }
  const std::string file_name = registry_instance_file_name(instance_id);
  bool removed = false;
  for (const std::string &path : registry_instance_file_paths(root)) {
    if (path_basename(path) != file_name) {
      continue;
    }
    std::error_code ec;
    if (std::filesystem::remove(to_fs_path(path), ec) && !ec) {
      removed = true;
    }
  }
  if (!removed) {
    return false;
  }
  return update_global_index();
}

std::vector<InstanceRecord> InstanceRegistry::list_all() {
  std::vector<InstanceRecord> records;
  const std::string root = ProjectStore::root_dir();
  if (root.empty()) {
    return records;
  }
  for (const std::string &path : registry_instance_file_paths(root)) {
    std::string content;
    if (!read_registry_file(path, content)) {
      LogSystem::instance().log(LogLevel::Warning, LogCategory::System,
                                 "Instance registry entry unreadable: " + path);
      continue;
    }
    InstanceRecord record;
    if (!record_from_json_text(content, record)) {
      LogSystem::instance().log(LogLevel::Warning, LogCategory::System,
                                 "Instance registry entry malformed: " + path);
      continue;
    }
    records.push_back(std::move(record));
  }
  return records;
}

bool InstanceRegistry::update_global_index() {
  const std::string path = ProjectStore::instances_index_path();
  if (path.empty()) {
    LogSystem::instance().log(LogLevel::Error, LogCategory::System,
                               "Instance registry index rejected: GDA home "
                               "directory is unresolved");
    return false;
  }
  const std::vector<InstanceRecord> records = list_all();
  godot_autopilot::util::JsonValue::Array items;
  for (const InstanceRecord &record : records) {
    items.push_back(record_to_json(record));
  }
  godot_autopilot::util::JsonValue::Object doc;
  doc["instances"] = godot_autopilot::util::JsonValue(std::move(items));
  return write_registry_file(path, godot_autopilot::util::JsonValue(std::move(doc)).Dump(2));
}

} // namespace godot_autopilot
