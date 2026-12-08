#include "app/commands/editor.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "app/commands/helpers.hpp"
#include "app/commands/project.hpp"
#include "app/native.hpp"
#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/process.hpp"
#include "services/store/registry.hpp"
#include "services/target/probe.hpp"

namespace gda {
namespace cli {
namespace app {

namespace store = gda::cli::services::store;

namespace {

using gda::cli::model::JsonValue;

constexpr char kRequiresNativeEndpoint[] =
    "no native IPC endpoint is available for this instance; pass --socket or --id from 'gda editor list'.";
constexpr char kEmptyListNote[] =
    "no CLI-started or plugin-indexed instances; add --probe <port> to probe one specific port (no port scanning).";
constexpr char kEmptyProbeNote[] =
    "no live instance answered on the probed port; check that the editor is running and the port is correct.";

std::string endpoint_kind_text(const services::session::Endpoint& endpoint) {
  if (endpoint.kind == services::session::EndpointKind::kTcp) return "tcp";
  if (endpoint.kind == services::session::EndpointKind::kPipe) return "pipe";
  return "unix";
}

JsonValue status_failure_payload(const std::string& message) {
  JsonValue payload = JsonValue::object();
  payload.set("schema_version", JsonValue::number(1));
  payload.set("ok", JsonValue::boolean(false));
  payload.set("error", JsonValue::string(message));
  JsonValue instance = JsonValue::object();
  instance.set("id", JsonValue::string(""));
  instance.set("pid", JsonValue::null_value());
  payload.set("instance", std::move(instance));
  payload.set("project", JsonValue::string(""));
  payload.set("version", JsonValue::string(""));
  payload.set("ipc_kind", JsonValue::string(""));
  payload.set("ready", JsonValue::boolean(false));
  payload.set("tool_count", JsonValue::number(0));
  payload.set("capabilities", JsonValue::object());
  return payload;
}

int status_failure(const CommandContext& context, const std::string& message, int exit_code) {
  write_payload(context, status_failure_payload(message), "editor.status", true);
  return exit_code;
}

JsonValue ping_failure_payload(const std::string& message) {
  JsonValue payload = JsonValue::object();
  payload.set("schema_version", JsonValue::number(1));
  payload.set("ok", JsonValue::boolean(false));
  payload.set("pong", JsonValue::boolean(false));
  payload.set("error", JsonValue::string(message));
  return payload;
}

struct ListEntry {
  std::string id;
  std::string source;
  std::string project;
  int port = 0;
  bool has_port = false;
  std::int64_t pid = 0;
  bool has_pid = false;
  bool pid_alive = false;
  bool has_endpoint_alive = false;
  bool endpoint_alive = false;
  bool live = false;
  std::string started_at;
  bool has_started_at = false;
  bool headless = false;
  bool has_headless = false;
};

JsonValue list_entry_json(const ListEntry& entry) {
  JsonValue value = JsonValue::object();
  value.set("id", JsonValue::string(entry.id));
  value.set("source", JsonValue::string(entry.source));
  value.set("project", JsonValue::string(entry.project));
  value.set("port", entry.has_port ? JsonValue::number(entry.port) : JsonValue::null_value());
  value.set("pid", entry.has_pid ? JsonValue::number(static_cast<double>(entry.pid)) : JsonValue::null_value());
  value.set("headless", entry.has_headless ? JsonValue::boolean(entry.headless) : JsonValue::null_value());
  value.set("startedAt", entry.has_started_at ? JsonValue::string(entry.started_at) : JsonValue::null_value());
  value.set("live", JsonValue::boolean(entry.live));
  JsonValue detail = JsonValue::object();
  detail.set("pid", JsonValue::boolean(entry.pid_alive));
  detail.set("endpoint",
             entry.has_endpoint_alive ? JsonValue::boolean(entry.endpoint_alive) : JsonValue::null_value());
  value.set("liveDetail", std::move(detail));
  return value;
}

struct ProjectAggregate {
  std::string project;
  int entries = 0;
  bool live = false;
  std::vector<int> ports;
};

}  // namespace

int editor_status(const CommandContext& context) {
  const spec::OptionsView& options = *context.options;
  const target::TargetResult resolution =
      target::resolve_native_target(selector_from(options), context.targets, context.cwd, context.plugin_root);
  if (!resolution.ok) return status_failure(context, resolution.failure.message, resolution.failure.exit_code);
  if (!resolution.target.has_endpoint) return status_failure(context, kRequiresNativeEndpoint, 2);

  const std::string identity = native_identity(resolution.target);
  const int auth = auth_timeout_millis(options);
  const NativeCall hello = native_call(resolution.target.endpoint, "hello", {}, identity, auth);
  if (!hello.ok) return status_failure(context, hello.message, 2);

  std::string instance_id = identity;
  const JsonValue* hello_instance = hello.result.find("instance_id");
  if (hello_instance != nullptr && hello_instance->is_string() && !hello_instance->as_string().empty()) {
    instance_id = hello_instance->as_string();
  }
  const NativeCall capability_call =
      native_call(resolution.target.endpoint, "capabilities.get", {}, instance_id, auth);
  if (!capability_call.ok) return status_failure(context, capability_call.message, 2);
  const NativeCall catalog = native_call(resolution.target.endpoint, "catalog.list", {{"limit", "4096", ""}},
                                         instance_id, request_timeout_millis(options));
  if (!catalog.ok) return status_failure(context, catalog.message, 2);
  const std::size_t tool_count = catalog.result.is_array() ? catalog.result.size() : 0;

  const target::ResolvedTarget& resolved = resolution.target;
  JsonValue payload = JsonValue::object();
  payload.set("schema_version", JsonValue::number(1));
  payload.set("ok", JsonValue::boolean(true));
  JsonValue instance = JsonValue::object();
  instance.set("id", JsonValue::string(instance_id));
  if (resolved.has_cli_instance) {
    instance.set("pid", JsonValue::number(static_cast<double>(resolved.instance.pid)));
  } else if (resolved.has_record && resolved.record.pid > 0) {
    instance.set("pid", JsonValue::number(static_cast<double>(resolved.record.pid)));
  } else {
    instance.set("pid", JsonValue::null_value());
  }
  payload.set("instance", std::move(instance));
  std::string project;
  if (resolved.has_record) {
    project = resolved.record.project_path;
  } else if (resolved.has_cli_instance) {
    project = resolved.instance.project;
  }
  payload.set("project", JsonValue::string(project));
  payload.set("version", JsonValue::string(resolved.plugin_version));
  payload.set("ipc_kind", JsonValue::string(endpoint_kind_text(resolved.endpoint)));
  payload.set("ready", JsonValue::boolean(true));
  payload.set("tool_count", JsonValue::number(static_cast<double>(tool_count)));
  payload.set("capabilities", capability_call.result.is_object() ? capability_call.result : JsonValue::object());
  write_payload(context, payload, "editor.status", true);
  return 0;
}

int editor_ping(const CommandContext& context) {
  const spec::OptionsView& options = *context.options;
  const target::TargetResult resolution =
      target::resolve_native_target(selector_from(options), context.targets, context.cwd, context.plugin_root);
  if (!resolution.ok) {
    write_payload(context, ping_failure_payload(resolution.failure.message), "editor.ping", true);
    return resolution.failure.exit_code;
  }
  if (!resolution.target.has_endpoint) {
    write_payload(context, ping_failure_payload(kRequiresNativeEndpoint), "editor.ping", true);
    return 2;
  }
  const std::string identity = native_identity(resolution.target);
  const NativeCall hello =
      native_call(resolution.target.endpoint, "hello", {}, identity, auth_timeout_millis(options));
  if (!hello.ok) {
    write_payload(context, ping_failure_payload(hello.message), "editor.ping", true);
    return 2;
  }
  std::string instance_id = identity;
  const JsonValue* hello_instance = hello.result.find("instance_id");
  if (hello_instance != nullptr && hello_instance->is_string() && !hello_instance->as_string().empty()) {
    instance_id = hello_instance->as_string();
  }
  JsonValue payload = JsonValue::object();
  payload.set("schema_version", JsonValue::number(1));
  payload.set("ok", JsonValue::boolean(true));
  payload.set("pong", JsonValue::boolean(true));
  payload.set("instance", JsonValue::string(instance_id));
  payload.set("ipc_kind", JsonValue::string(endpoint_kind_text(resolution.target.endpoint)));
  write_payload(context, payload, "editor.ping", true);
  return 0;
}

int editor_list(const CommandContext& context) {
  const spec::OptionsView& options = *context.options;
  std::string probe_text;
  const bool has_probe = options.option_text("probe", probe_text) && !probe_text.empty();
  int probe_port = 0;
  if (has_probe) {
    bool digits = !probe_text.empty();
    for (const char ch : probe_text) {
      if (ch < '0' || ch > '9') digits = false;
    }
    const long parsed = digits ? std::strtol(probe_text.c_str(), nullptr, 10) : 0;
    if (!digits || parsed < 1 || parsed > 65535) {
      return report_failure(context, "editor.list",
                            "--probe-port for list must be a port in 1-65535, got: " + probe_text,
                            std::string(), 3, false, false);
    }
    probe_port = static_cast<int>(parsed);
  }

  std::vector<ListEntry> entries;
  std::vector<target::PluginInstanceRecord> records;
  target::read_plugin_instance_index(context.plugin_root, records);
  store::RegistryData registry;
  std::string registry_error;
  if (store::registry_load(context.cli_home, registry, registry_error) == store::RegistryStatus::kOk) {
    for (const store::RegistryEntry& entry : registry.instances) {
      ListEntry listed;
      listed.id = entry.id;
      listed.source = "cli";
      listed.project = entry.project;
      listed.port = entry.port;
      listed.has_port = entry.port > 0;
      listed.pid = entry.pid;
      listed.has_pid = entry.pid > 0;
      listed.pid_alive = listed.has_pid && gda::cli::platform::process_is_alive(entry.pid);
      listed.has_headless = true;
      listed.headless = entry.headless;
      listed.started_at = entry.started_at;
      listed.has_started_at = !entry.started_at.empty();
      listed.live = listed.pid_alive;
      entries.push_back(listed);
    }
  }
  std::sort(records.begin(), records.end(), [](const target::PluginInstanceRecord& left,
                                               const target::PluginInstanceRecord& right) {
    return left.started_at > right.started_at;
  });
  for (const target::PluginInstanceRecord& record : records) {
    bool duplicate = false;
    for (const ListEntry& known : entries) {
      if (known.source != "cli") continue;
      if (record.pid > 0 && known.has_pid && known.pid == record.pid) duplicate = true;
      if (record.port > 0 && known.has_port && known.port == record.port) duplicate = true;
    }
    if (duplicate) continue;
    ListEntry entry;
    entry.id = record.instance_id;
    entry.source = "plugin";
    entry.project = record.project_path;
    entry.port = record.port;
    entry.has_port = record.port > 0;
    entry.pid = record.pid;
    entry.has_pid = record.pid > 0;
    entry.pid_alive = entry.has_pid && gda::cli::platform::process_is_alive(record.pid);
    entry.live = entry.pid_alive;
    entries.push_back(entry);
  }

  if (has_probe && target::probe_tcp("127.0.0.1", static_cast<std::uint16_t>(probe_port),
                                     target::kProbeTimeoutMillis)) {
    ListEntry entry;
    entry.id = "probe:" + std::to_string(probe_port);
    entry.source = "probe";
    entry.port = probe_port;
    entry.has_port = true;
    entry.live = true;
    entry.has_endpoint_alive = true;
    entry.endpoint_alive = true;
    entries.push_back(entry);
  }

  for (ListEntry& entry : entries) {
    if (!entry.has_port || entry.source == "probe") continue;
    const bool alive = target::endpoint_alive(entry.port);
    entry.has_endpoint_alive = true;
    entry.endpoint_alive = alive;
    entry.live = entry.pid_alive || alive;
  }

  if (options.option_boolean("stale")) {
    std::vector<ListEntry> stale;
    for (const ListEntry& entry : entries) {
      if (!entry.live) stale.push_back(entry);
    }
    entries = stale;
  }

  if (options.option_boolean("all")) {
    std::vector<ProjectSummary> projects;
    project_list_summaries(context.plugin_root, projects);
    std::vector<ListEntry> extras;
    for (const ProjectSummary& summary : projects) {
      if (summary.path.empty() || summary.live) continue;
      bool covered = false;
      for (const ListEntry& entry : entries) {
        if (entry.project == summary.path) {
          covered = true;
          break;
        }
      }
      if (covered) continue;
      ListEntry entry;
      entry.id = "project:" + summary.hash;
      entry.source = "project";
      entry.project = summary.path;
      if (!summary.last_active.empty()) {
        entry.started_at = summary.last_active;
        entry.has_started_at = true;
      }
      extras.push_back(entry);
    }
    for (const ListEntry& entry : extras) entries.push_back(entry);
  }

  if (options.option_boolean("projectsView")) {
    std::vector<ProjectAggregate> aggregates;
    for (const ListEntry& entry : entries) {
      const std::string key = entry.project.empty() ? std::string("(unknown)") : entry.project;
      ProjectAggregate* aggregate = nullptr;
      for (ProjectAggregate& candidate : aggregates) {
        if (candidate.project == key) {
          aggregate = &candidate;
          break;
        }
      }
      if (aggregate == nullptr) {
        ProjectAggregate created;
        created.project = key;
        aggregates.push_back(created);
        aggregate = &aggregates.back();
      }
      aggregate->entries += 1;
      aggregate->live = aggregate->live || entry.live;
      if (entry.has_port) {
        bool seen = false;
        for (const int port : aggregate->ports) {
          if (port == entry.port) seen = true;
        }
        if (!seen) aggregate->ports.push_back(entry.port);
      }
    }
    std::sort(aggregates.begin(), aggregates.end(), [](const ProjectAggregate& left, const ProjectAggregate& right) {
      return left.project < right.project;
    });
    JsonValue payload = JsonValue::array();
    for (const ProjectAggregate& aggregate : aggregates) {
      JsonValue group = JsonValue::object();
      group.set("project", JsonValue::string(aggregate.project));
      group.set("entries", JsonValue::number(aggregate.entries));
      group.set("live", JsonValue::boolean(aggregate.live));
      JsonValue ports = JsonValue::array();
      for (const int port : aggregate.ports) ports.push(JsonValue::number(port));
      group.set("ports", std::move(ports));
      payload.push(std::move(group));
    }
    write_payload(context, std::move(payload), "editor.list", true);
    return 0;
  }

  JsonValue payload = JsonValue::array();
  for (const ListEntry& entry : entries) payload.push(list_entry_json(entry));
  const bool empty = entries.empty();
  write_payload(context, std::move(payload), "editor.list", true);
  if (empty) error_line(has_probe ? kEmptyProbeNote : kEmptyListNote);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
