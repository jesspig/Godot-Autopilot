#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "services/session/session.hpp"

namespace gda {
namespace cli {
namespace services {
namespace target {

constexpr char kNativeIpcProtocol[] = "gda-ipc-v1";
constexpr int kNativeIpcVersion = 1;

struct PluginEndpointRecord {
  bool present = false;
  session::Endpoint endpoint;
  std::string protocol;
  std::string framing;
  std::string auth;
  int version = 1;
};

struct PluginInstanceRecord {
  std::string instance_id;
  int port = 0;
  std::int64_t pid = -1;
  std::string project_path;
  PluginEndpointRecord ipc;
  std::int64_t started_at = 0;
  std::string version;

  bool has_native_endpoint() const { return port > 0 || ipc.present; }
  int native_port() const { return port > 0 ? port : (ipc.present ? ipc.endpoint.port : 0); }
};

std::string plugin_index_root();
bool read_plugin_instance_index(std::string_view root, std::vector<PluginInstanceRecord>& out);
bool parse_plugin_instance_document(std::string_view text, PluginInstanceRecord& out);
const PluginInstanceRecord* find_plugin_record_by_project(const std::vector<PluginInstanceRecord>& records,
                                                          std::string_view project_path);
const PluginInstanceRecord* find_plugin_record_by_port(const std::vector<PluginInstanceRecord>& records,
                                                       int port);

}  // namespace target
}  // namespace services
}  // namespace cli
}  // namespace gda
