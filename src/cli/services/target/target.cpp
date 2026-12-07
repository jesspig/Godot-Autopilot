#include "services/target/target.hpp"

#include <cstddef>
#include <string>
#include <vector>

#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/target/probe.hpp"
#include "services/target/security.hpp"

namespace gda {
namespace cli {
namespace services {
namespace target {
namespace {

constexpr char kSingleSelectorMessage[] = "use only one of --id/--socket/--port/--project";
constexpr char kAmbiguousSuggestion[] = "Use --id to select exactly one instance.";

TargetFailure usage_failure(const std::string& message) {
  TargetFailure failure;
  failure.failed = true;
  failure.exit_code = 3;
  failure.message = message;
  return failure;
}

TargetFailure transport_failure(const std::string& message, const std::string& suggestion) {
  TargetFailure failure;
  failure.failed = true;
  failure.exit_code = 2;
  failure.message = message;
  failure.suggestion = suggestion;
  return failure;
}

std::string join_chain(const std::vector<std::string>& levels) {
  std::string chain;
  for (std::size_t index = 0; index < levels.size(); ++index) {
    if (index > 0) chain.push_back(',');
    chain += levels[index];
  }
  return chain;
}

bool socket_matches_owner(const PluginInstanceRecord& record) {
  if (!record.ipc.present || record.ipc.endpoint.path.empty()) return false;
  SocketPathIdentity identity;
  if (!parse_socket_path_identity(record.ipc.endpoint.path, identity)) return true;
  if (record.pid <= 0) return true;
  return identity.pid == record.pid;
}

ResolvedTarget resolved_target(int port, const std::string& source, const std::string& chain,
                               const PluginInstanceRecord* record) {
  ResolvedTarget target;
  target.port = port;
  target.source = source;
  target.chain = chain;
  if (record != nullptr) {
    target.has_record = true;
    target.record = *record;
    target.instance_id = record->instance_id;
    target.plugin_version = record->version;
    if (record->ipc.present) {
      target.has_endpoint = true;
      target.endpoint = record->ipc.endpoint;
    }
  }
  return target;
}

void add_candidates(const std::vector<PluginInstanceRecord>& records, TargetFailure& failure) {
  for (const PluginInstanceRecord& record : records) {
    TargetCandidate candidate;
    candidate.id = record.instance_id;
    candidate.project = record.project_path;
    candidate.port = record.native_port();
    candidate.pid = record.pid;
    failure.candidates.push_back(candidate);
  }
}

bool live_record(const PluginInstanceRecord& record) {
  return record.pid > 0 && gda::cli::platform::process_is_alive(record.pid);
}

TargetResult resolve_by_id(const TargetSelector& selector, const TargetContext& context,
                           const std::vector<PluginInstanceRecord>& records) {
  TargetResult result;
  for (const PluginInstanceRecord& record : records) {
    if (record.instance_id != selector.id) continue;
    if (!socket_matches_owner(record)) continue;
    if (!live_record(record)) continue;
    result.ok = true;
    result.target = resolved_target(record.native_port(), "id", "id", &record);
    return result;
  }
  InstanceEntry entry;
  if (context.find_by_id == nullptr || !context.find_by_id(selector.id, entry)) {
    result.failure = transport_failure(
        "unknown instance: " + selector.id + " (run 'gda editor list' to see running instances)", std::string());
    result.failure.source = "id";
    result.failure.chain = join_chain({"id", "plugin-index", "cli-registry"});
    return result;
  }
  TargetFailure freshness;
  if (!assert_instance_fresh(entry, freshness)) {
    result.failure = freshness;
    result.failure.source = "id";
    result.failure.chain = join_chain({"id", "cli-registry"});
    return result;
  }
  const PluginInstanceRecord* record = find_plugin_record_by_port(records, entry.port);
  result.ok = true;
  result.target = resolved_target(entry.port, "id", "id", record);
  result.target.has_cli_instance = true;
  result.target.instance = entry;
  if (result.target.instance_id.empty()) result.target.instance_id = entry.id;
  return result;
}

TargetResult resolve_by_socket(const TargetSelector& selector, const std::vector<PluginInstanceRecord>& records,
                               std::string_view cwd) {
  TargetResult result;
  const std::string socket_path = gda::cli::platform::path_absolute(
      gda::cli::platform::path_is_absolute(selector.socket_text) ? selector.socket_text
                                                                : gda::cli::platform::path_join(cwd, selector.socket_text));
  std::vector<PluginInstanceRecord> matched;
  for (const PluginInstanceRecord& record : records) {
    if (!record.ipc.present || record.ipc.endpoint.path.empty()) continue;
    const std::string record_path = gda::cli::platform::path_absolute(record.ipc.endpoint.path);
    if (gda::cli::platform::path_key(record_path) != gda::cli::platform::path_key(socket_path)) continue;
    if (!socket_matches_owner(record)) continue;
    matched.push_back(record);
  }
  std::vector<PluginInstanceRecord> live;
  for (const PluginInstanceRecord& record : matched) {
    if (live_record(record)) live.push_back(record);
  }
  if (live.size() > 1) {
    result.failure = transport_failure(
        "--socket " + selector.socket_text + " matches " + std::to_string(live.size()) +
            " live instances; select one with --id",
        kAmbiguousSuggestion);
    result.failure.ambiguous = true;
    result.failure.source = "socket";
    result.failure.chain = "socket";
    add_candidates(live, result.failure);
    return result;
  }
  const PluginInstanceRecord* record = live.empty() ? nullptr : &live.front();
  if (record == nullptr && !matched.empty()) record = &matched.front();
  ResolvedTarget target = resolved_target(record == nullptr ? 0 : record->native_port(), "socket", "socket", record);
  if (target.has_record && target.record.ipc.present) {
    target.has_endpoint = true;
    target.endpoint = target.record.ipc.endpoint;
  } else {
    target.has_endpoint = true;
    target.endpoint.kind = session::EndpointKind::kUnix;
    target.endpoint.path = socket_path;
  }
  result.ok = true;
  result.target = target;
  return result;
}

TargetResult resolve_by_project(const TargetSelector& selector, const TargetContext& context,
                                const std::vector<PluginInstanceRecord>& records, std::string_view cwd) {
  TargetResult result;
  const bool scoped = !selector.project.empty();
  const std::string project_path =
      scoped ? gda::cli::platform::path_absolute(selector.project) : std::string(cwd);
  const std::string source = scoped ? "project" : "cwd";
  const PluginInstanceRecord* record = find_plugin_record_by_project(records, project_path);
  if (record != nullptr && record->has_native_endpoint()) {
    result.ok = true;
    result.target = resolved_target(record->native_port(), source, "plugin-index", record);
    return result;
  }
  if (context.find_live_by_project != nullptr) {
    InstanceEntry entry;
    if (context.find_live_by_project(project_path, entry)) {
      result.ok = true;
      result.target = resolved_target(entry.port, source, "cli-registry", record);
      result.target.has_cli_instance = true;
      result.target.instance = entry;
      if (result.target.instance_id.empty()) result.target.instance_id = entry.id;
      return result;
    }
  }
  result.failure = transport_failure(
      "no running Godot Autopilot instance for " + project_path,
      "open the editor with the plugin enabled, or run 'gda start' and then 'gda list' to confirm the instance.");
  result.failure.source = source;
  result.failure.chain = join_chain({"plugin-index", "cli-registry"});
  return result;
}

void check_project_ambiguity(const TargetSelector& selector, const std::vector<PluginInstanceRecord>& records,
                             std::string_view cwd, TargetResult& result) {
  const bool scoped = !selector.project.empty();
  const std::string project_path =
      scoped ? gda::cli::platform::path_absolute(selector.project) : std::string(cwd);
  const std::string key = gda::cli::platform::path_key(project_path);
  std::vector<PluginInstanceRecord> matches;
  for (const PluginInstanceRecord& record : records) {
    if (record.project_path.empty()) continue;
    if (gda::cli::platform::path_key(record.project_path) != key) continue;
    if (!live_record(record)) continue;
    matches.push_back(record);
  }
  if (matches.size() <= 1) return;
  result.ok = false;
  result.target = ResolvedTarget();
  result.failure = transport_failure(
      "project " + project_path + " has " + std::to_string(matches.size()) + " live instances; select one with --id",
      kAmbiguousSuggestion);
  result.failure.ambiguous = true;
  result.failure.source = scoped ? "project" : "cwd";
  result.failure.chain = "plugin-index";
  add_candidates(matches, result.failure);
}

}  // namespace

bool assert_single_selector(const TargetSelector& selector, TargetFailure& failure) {
  int primary = 0;
  if (!selector.id.empty()) ++primary;
  if (!selector.project.empty()) ++primary;
  if (!selector.socket_text.empty()) ++primary;
  if (primary > 1) {
    failure = usage_failure(kSingleSelectorMessage);
    return false;
  }
  return true;
}

bool reject_legacy_transport_env(TargetFailure& failure) {
  std::string port;
  std::string host;
  const bool has_port = gda::cli::platform::env_get_non_empty("GODOT_AUTOPILOT_PORT", port);
  const bool has_host = gda::cli::platform::env_get_non_empty("GODOT_AUTOPILOT_HOST", host);
  if (!has_port && !has_host) return true;
  failure = usage_failure("GODOT_AUTOPILOT_PORT/GODOT_AUTOPILOT_HOST 不再支持；请使用 --id 或 --project");
  failure.suggestion = "Unset both variables and select a running instance by --id or --project.";
  failure.detail_code = "transport_env_refused";
  if (has_port) failure.variables.push_back("GODOT_AUTOPILOT_PORT");
  if (has_host) failure.variables.push_back("GODOT_AUTOPILOT_HOST");
  return false;
}

bool assert_instance_fresh(const InstanceEntry& entry, TargetFailure& failure) {
  if (!gda::cli::platform::process_is_alive(entry.pid)) {
    failure = transport_failure(
        "stale instance " + entry.id + " (pid " + std::to_string(entry.pid) +
            ") is no longer running; run 'gda editor list' and select a live instance.",
        std::string());
    return false;
  }
  if (entry.started_at > 0) {
    std::int64_t observed = 0;
    if (gda::cli::platform::process_start_time_millis(entry.pid, observed)) {
      if (!matches_process_identity(entry.pid, std::to_string(entry.started_at), entry.pid,
                                    std::to_string(observed))) {
        failure = transport_failure(
            "stale instance " + entry.id + " (pid " + std::to_string(entry.pid) +
                ") no longer matches its recorded start time; refusing to pin a reused pid.",
            std::string());
        return false;
      }
    }
  }
  return true;
}

TargetResult resolve_native_target(const TargetSelector& selector, const TargetContext& context,
                                   std::string_view cwd, std::string_view plugin_root) {
  TargetResult result;
  TargetFailure selector_failure;
  if (!assert_single_selector(selector, selector_failure)) {
    result.failure = selector_failure;
    return result;
  }
  TargetFailure env_failure;
  if (!reject_legacy_transport_env(env_failure)) {
    result.failure = env_failure;
    return result;
  }
  if (selector.has_port) {
    result.failure = usage_failure("--port 不再支持；请使用 --id 或 --project");
    result.failure.suggestion = "Use --id or --project to select a running instance.";
    return result;
  }

  std::vector<PluginInstanceRecord> records;
  read_plugin_instance_index(plugin_root, records);

  if (!selector.id.empty()) return resolve_by_id(selector, context, records);
  if (!selector.socket_text.empty()) return resolve_by_socket(selector, records, cwd);

  TargetResult by_project = resolve_by_project(selector, context, records, cwd);
  if (!by_project.ok) return by_project;
  if (by_project.target.chain == "plugin-index" || by_project.target.chain == "cli-registry") {
    TargetResult scoped = by_project;
    check_project_ambiguity(selector, records, cwd, scoped);
    if (!scoped.ok) return scoped;
  }
  if (by_project.target.instance_id.empty() && by_project.target.has_record) {
    by_project.target.instance_id = by_project.target.record.instance_id;
  }
  return by_project;
}

}  // namespace target
}  // namespace services
}  // namespace cli
}  // namespace gda
