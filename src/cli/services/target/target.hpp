#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "services/session/session.hpp"
#include "services/target/plugin_index.hpp"

namespace gda {
namespace cli {
namespace services {
namespace target {

struct InstanceEntry {
  std::string id;
  std::string project;
  int port = 0;
  std::int64_t pid = 0;
  std::int64_t started_at = 0;
};

struct TargetSelector {
  std::string id;
  std::string project;
  std::string socket_text;
  bool has_port = false;
};

struct TargetContext {
  std::function<bool(std::string_view id, InstanceEntry& out)> find_by_id;
  std::function<bool(std::string_view project_path, InstanceEntry& out)> find_live_by_project;
};

struct TargetCandidate {
  std::string id;
  std::string project;
  int port = 0;
  std::int64_t pid = 0;
};

struct ResolvedTarget {
  bool has_cli_instance = false;
  InstanceEntry instance;
  int port = 0;
  std::string source;
  std::string chain;
  std::string instance_id;
  bool has_record = false;
  PluginInstanceRecord record;
  bool has_endpoint = false;
  session::Endpoint endpoint;
  std::string plugin_version;
};

struct TargetFailure {
  bool failed = false;
  int exit_code = 2;
  std::string message;
  std::string suggestion;
  std::string source;
  std::string chain;
  bool ambiguous = false;
  std::vector<TargetCandidate> candidates;
  std::string detail_code;
  std::vector<std::string> variables;
};

struct TargetResult {
  bool ok = false;
  ResolvedTarget target;
  TargetFailure failure;
};

bool assert_single_selector(const TargetSelector& selector, TargetFailure& failure);
bool reject_legacy_transport_env(TargetFailure& failure);
bool assert_instance_fresh(const InstanceEntry& entry, TargetFailure& failure);

TargetResult resolve_native_target(const TargetSelector& selector, const TargetContext& context,
                                   std::string_view cwd, std::string_view plugin_root);

}  // namespace target
}  // namespace services
}  // namespace cli
}  // namespace gda
