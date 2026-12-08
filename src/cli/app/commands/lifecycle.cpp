#include "app/commands/lifecycle.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include <version.hpp>

#include "app/commands/helpers.hpp"
#include "app/native.hpp"
#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/docs/engine.hpp"
#include "services/store/registry.hpp"
#include "services/target/plugin_index.hpp"
#include "services/target/probe.hpp"
#include "services/target/target.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

namespace store = gda::cli::services::store;
namespace target = gda::cli::services::target;
namespace docs = gda::cli::services::docs;

constexpr int kDefaultWaitSeconds = 60;
constexpr int kDefaultStopWaitSeconds = 10;
constexpr int kReadyPollMillis = 500;
constexpr int kImportTimeoutMillis = 120000;
constexpr char kMultiInstanceEnv[] = "GODOT_AUTOPILOT_ALLOW_MULTI_INSTANCE";

int parse_wait(const spec::OptionsView& options, int fallback, std::string& error) {
  std::string text;
  if (!options.option_text("waitText", text) || text.empty()) return fallback;
  for (const char ch : text) {
    if (ch < '0' || ch > '9') {
      error = "--wait must be a non-negative integer, got: " + text;
      return -1;
    }
  }
  return std::atoi(text.c_str());
}

std::string project_path_of(const CommandContext& context) {
  std::string project;
  if (context.options->option_text("project", project) && !project.empty()) {
    return gda::cli::platform::path_absolute(project);
  }
  return context.cwd;
}

bool multi_instance_allowed() {
  std::string value;
  return gda::cli::platform::env_get_non_empty(kMultiInstanceEnv, value);
}

struct ActiveInstance {
  std::string id;
  std::int64_t pid = 0;
};

bool detect_active_instance(const CommandContext& context, const std::string& project, ActiveInstance& out) {
  store::RegistryData registry;
  std::string error;
  if (store::registry_load(context.cli_home, registry, error) == store::RegistryStatus::kOk) {
    const std::string key = store::registry_project_key(project);
    for (const store::RegistryEntry& entry : registry.instances) {
      if (entry.project.empty() || store::registry_project_key(entry.project) != key) continue;
      if (entry.pid <= 0 || !gda::cli::platform::process_is_alive(entry.pid)) continue;
      out.id = entry.id;
      out.pid = entry.pid;
      return true;
    }
  }
  std::vector<target::PluginInstanceRecord> records;
  target::read_plugin_instance_index(context.plugin_root, records);
  const std::string key = gda::cli::platform::path_key(project);
  for (const target::PluginInstanceRecord& record : records) {
    if (record.project_path.empty()) continue;
    if (gda::cli::platform::path_key(record.project_path) != key) continue;
    if (record.pid <= 0 || !gda::cli::platform::process_is_alive(record.pid)) continue;
    out.id = record.instance_id;
    out.pid = record.pid;
    return true;
  }
  return false;
}

std::string logs_dir(const CommandContext& context) {
  return gda::cli::platform::path_join(context.cli_home, "logs");
}

bool wait_for_plugin_record(const CommandContext& context, const std::string& project, std::int64_t pid,
                            int wait_seconds, target::PluginInstanceRecord& out) {
  const std::int64_t deadline = gda::cli::platform::clock_monotonic_millis() + wait_seconds * 1000;
  const std::string key = gda::cli::platform::path_key(project);
  for (;;) {
    std::vector<target::PluginInstanceRecord> records;
    target::read_plugin_instance_index(context.plugin_root, records);
    for (const target::PluginInstanceRecord& record : records) {
      if (record.pid != pid) continue;
      if (!record.project_path.empty() && gda::cli::platform::path_key(record.project_path) != key) continue;
      out = record;
      return true;
    }
    if (gda::cli::platform::clock_monotonic_millis() >= deadline) return false;
    gda::cli::platform::sleep_millis(kReadyPollMillis);
  }
}

int rollback_start(const CommandContext& context, std::int64_t pid, const std::string& pending_log,
                   const std::string& message, const std::string& suggestion) {
  const gda::cli::platform::Termination termination = gda::cli::platform::process_terminate(pid, false);
  std::string error;
  gda::cli::platform::fs_remove_file(pending_log, error);
  const std::string note = gda::cli::platform::process_termination_note(termination.outcome, pid);
  return report_failure(context, "editor.start", message + "; " + note, suggestion, 2,
                        termination.outcome == gda::cli::platform::TerminationOutcome::Failed, false);
}

bool run_import_step(const std::string& binary, const std::string& project, std::string& error) {
  error.clear();
  gda::cli::platform::ProcessLaunch launch;
  launch.executable = binary;
  launch.arguments = {"--headless", "--import", "--path", project};
  const gda::cli::platform::ProcessStart started = gda::cli::platform::process_launch(launch);
  if (!started.started) {
    error = started.error;
    return false;
  }
  int exit_code = -1;
  if (!gda::cli::platform::process_wait_for(started.pid, kImportTimeoutMillis, exit_code)) {
    gda::cli::platform::process_terminate(started.pid, false);
    error = "the import pre-step timed out";
    return false;
  }
  if (exit_code != 0) {
    error = "the import pre-step exited with code " + std::to_string(exit_code);
    return false;
  }
  return true;
}

JsonValue instance_json(const std::string& id, const std::string& project, int port, std::int64_t pid,
                        bool headless, const std::string& godot, const std::string& log,
                        const std::string& started_at) {
  JsonValue instance = JsonValue::object();
  instance.set("id", JsonValue::string(id));
  instance.set("pid", JsonValue::number(static_cast<double>(pid)));
  instance.set("project", JsonValue::string(project));
  instance.set("port", JsonValue::number(port));
  instance.set("headless", JsonValue::boolean(headless));
  instance.set("godot", JsonValue::string(godot));
  instance.set("log", JsonValue::string(log));
  instance.set("started_at", JsonValue::string(started_at));
  return instance;
}

struct StopTarget {
  bool found = false;
  std::string id;
  std::string project;
  std::int64_t pid = 0;
  int port = 0;
  bool headless = false;
  std::string godot;
  std::string log;
  std::string started_at;
};

bool resolve_stop_target(const CommandContext& context, StopTarget& out, std::string& error) {
  const spec::OptionsView& options = *context.options;
  std::string id;
  if (!options.positionals().empty()) id = options.positionals()[0];
  if (id.empty()) options.option_text("id", id);
  std::string project;
  options.option_text("project", project);
  store::RegistryData registry;
  if (store::registry_load(context.cli_home, registry, error) != store::RegistryStatus::kOk) return false;
  for (const store::RegistryEntry& entry : registry.instances) {
    if (!id.empty() && entry.id != id) continue;
    if (id.empty() && !project.empty() &&
        store::registry_project_key(entry.project) != store::registry_project_key(project)) {
      continue;
    }
    out.found = true;
    out.id = entry.id;
    out.project = entry.project;
    out.pid = entry.pid;
    out.port = entry.instance_port > 0 ? entry.instance_port : entry.port;
    out.headless = entry.headless;
    out.godot = entry.godot;
    out.log = entry.log;
    out.started_at = entry.started_at;
    return true;
  }
  if (!id.empty() || !project.empty()) {
    std::vector<target::PluginInstanceRecord> records;
    target::read_plugin_instance_index(context.plugin_root, records);
    for (const target::PluginInstanceRecord& record : records) {
      if (!id.empty() && record.instance_id != id) continue;
      if (id.empty() &&
          gda::cli::platform::path_key(record.project_path) != gda::cli::platform::path_key(project)) {
        continue;
      }
      out.found = true;
      out.id = record.instance_id;
      out.project = record.project_path;
      out.pid = record.pid;
      out.port = record.native_port();
      out.started_at = gda::cli::platform::clock_format_iso_millis(record.started_at);
      return true;
    }
  }
  return true;
}

void remove_registry_entry(const CommandContext& context, const std::string& id) {
  store::RegistryData registry;
  std::string error;
  if (store::registry_load(context.cli_home, registry, error) != store::RegistryStatus::kOk) return;
  std::vector<store::RegistryEntry> kept;
  for (const store::RegistryEntry& entry : registry.instances) {
    if (entry.id != id) kept.push_back(entry);
  }
  if (kept.size() == registry.instances.size()) return;
  registry.instances = kept;
  std::string save_error;
  store::registry_save(context.cli_home, registry, save_error);
}

int stop_usage() {
  error_line("usage: gda stop <id> [--force-stop] [--force-any] [--wait <sec>] | gda stop (--id <id> | --project "
             "<dir>) [--force-stop] [--force-any] [--wait <sec>]");
  return 3;
}

int restart_usage() {
  error_line("usage: gda restart <id> [--force-stop] [--force-any] [--wait <sec>] | gda restart (--id <id> | "
             "--project <dir>) [--force-stop] [--force-any] [--wait <sec>]");
  return 3;
}

bool has_selector(const CommandContext& context) {
  const spec::OptionsView& options = *context.options;
  if (!options.positionals().empty() && !options.positionals()[0].empty()) return true;
  std::string id;
  if (options.option_text("id", id) && !id.empty()) return true;
  std::string project;
  if (options.option_text("project", project) && !project.empty()) return true;
  return false;
}

}  // namespace

int start_editor(const CommandContext& context, const ChannelFactory& factory, bool emit_output) {
  const spec::OptionsView& options = *context.options;
  const std::string project = project_path_of(context);
  std::string error;
  const int wait_seconds = parse_wait(options, kDefaultWaitSeconds, error);
  if (wait_seconds < 0) {
    return report_failure(context, "editor.start", error, std::string(), 3, false, true);
  }
  if (!multi_instance_allowed()) {
    ActiveInstance active;
    if (detect_active_instance(context, project, active)) {
      return report_failure(context, "editor.start",
                            "an instance for " + project + " is already running (pid " +
                                std::to_string(active.pid) + ")",
                            "Stop it with 'gda stop --id " + active.id + "', or set " +
                                std::string(kMultiInstanceEnv) + "=1 to allow a second instance.",
                            2, false, false);
    }
  }
  std::string godot;
  options.option_text("godot", godot);
  docs::EngineResolution engine;
  if (!docs::resolve_engine(godot, project, context.plugin_root, engine, error)) {
    return report_failure(context, "editor.start", error,
                          "Pass --godot <path> to a Godot executable that matches the project.", 2, false,
                          false);
  }
  const std::string binary = engine.binary;
  if (binary.empty()) {
    return report_failure(context, "editor.start",
                          "no Godot binary is available for engine " + engine.key,
                          "Pass --godot <path> to a Godot executable that matches the project.", 2, false,
                          false);
  }
  const bool no_import = options.option_boolean("--no-import") || options.option_boolean("noImport");
  if (!no_import) {
    std::string import_error;
    if (!run_import_step(binary, project, import_error)) {
      error_line("import pre-step failed (non-fatal): " + import_error);
    }
  }
  const bool headless = options.boolean("--headless");
  const std::string directory = logs_dir(context);
  if (!gda::cli::platform::fs_make_directories(directory, error)) {
    return report_failure(context, "editor.start", error, std::string(), 2, false, false);
  }
  const std::string pending_log =
      gda::cli::platform::path_join(directory, ".pending-" + std::to_string(gda::cli::platform::clock_now_millis()) +
                                                   ".log");
  gda::cli::platform::ProcessLaunch launch;
  launch.executable = binary;
  launch.arguments = {"--path", project};
  if (headless) launch.arguments.push_back("--headless");
  launch.log_path = pending_log;
  launch.environment.push_back({"GDA_FORCE_HEADLESS", headless ? "1" : "0"});
  const gda::cli::platform::ProcessStart started = gda::cli::platform::process_launch(launch);
  if (!started.started) {
    std::string ignored;
    gda::cli::platform::fs_remove_file(pending_log, ignored);
    return report_failure(context, "editor.start", "failed to launch the editor executable: " + started.error,
                          std::string(), 2, false, false);
  }
  const std::string id = "p" + std::to_string(started.pid);
  target::PluginInstanceRecord record;
  if (wait_seconds > 0 && !wait_for_plugin_record(context, project, started.pid, wait_seconds, record)) {
    return rollback_start(context, started.pid, pending_log,
                          "the editor did not report readiness within " + std::to_string(wait_seconds) + "s",
                          "raise --wait, or check that the Godot Autopilot plugin is enabled and its native "
                          "control plane started");
  }
  const std::string final_log = gda::cli::platform::path_join(directory, id + ".log");
  std::string rename_error;
  const bool renamed = gda::cli::platform::fs_rename(pending_log, final_log, rename_error);
  const std::string log_path = renamed ? final_log : pending_log;

  const int port = record.native_port();
  std::int64_t started_at = gda::cli::platform::clock_now_millis();
  std::int64_t observed = 0;
  if (gda::cli::platform::process_start_time_millis(started.pid, observed)) started_at = observed;

  store::RegistryData registry;
  std::string registry_error;
  if (store::registry_load(context.cli_home, registry, registry_error) == store::RegistryStatus::kOk) {
    std::vector<store::RegistryEntry> kept;
    for (const store::RegistryEntry& entry : registry.instances) {
      if (entry.id != id) kept.push_back(entry);
    }
    store::RegistryEntry entry;
    entry.id = id;
    entry.project = project;
    entry.project_path = project;
    entry.port = port;
    entry.instance_port = port;
    entry.pid = started.pid;
    entry.started_at = gda::cli::platform::clock_format_iso_millis(started_at);
    entry.headless = headless;
    entry.godot = binary;
    entry.log = log_path;
    entry.raw = JsonValue::object();
    kept.push_back(entry);
    registry.instances = kept;
    std::string save_error;
    if (store::registry_save(context.cli_home, registry, save_error) != store::RegistryStatus::kOk) {
      return rollback_start(context, started.pid, pending_log,
                            "the editor started but could not be registered: " + save_error,
                            "Fix the CLI state directory and retry 'gda start'.");
    }
  }
  if (options.boolean("--play")) {
    NativeCall play = native_tool_call(record.ipc.endpoint, "play_editor_current_scene", {}, record.instance_id,
                                       5000, factory);
    if (!play.ok) error_line("play request failed (non-fatal): " + play.message);
  }
  JsonValue payload = JsonValue::object();
  payload.set("ok", JsonValue::boolean(true));
  payload.set("started", JsonValue::boolean(true));
  payload.set("instance", instance_json(id, project, port, started.pid, headless, binary, log_path,
                                        gda::cli::platform::clock_format_iso_millis(started_at)));
  if (emit_output) write_payload(context, std::move(payload), "editor.start", true);
  return 0;
}

int stop_editor(const CommandContext& context) {
  if (!has_selector(context)) return stop_usage();
  std::string error;
  StopTarget target_instance;
  if (!resolve_stop_target(context, target_instance, error) || !target_instance.found) {
    return report_failure(context, "editor.stop",
                          error.empty() ? std::string("no running Godot Autopilot instance matches the selector")
                                        : error,
                          "Run 'gda editor list' and pass --id.", 2, false, false);
  }
  const spec::OptionsView& options = *context.options;
  int wait_seconds = kDefaultStopWaitSeconds;
  const int parsed = parse_wait(options, kDefaultStopWaitSeconds, error);
  if (parsed < 0) return report_failure(context, "editor.stop", error, std::string(), 3, false, false);
  wait_seconds = parsed;
  const bool force = options.option_boolean("force") || options.option_boolean("--force-stop") ||
                     target_instance.headless;
  if (target_instance.port > 0 && !options.option_boolean("--force-any")) {
    std::int64_t observed = 0;
    if (gda::cli::platform::process_start_time_millis(target_instance.pid, observed) && observed != 0) {
      gda::cli::platform::sleep_millis(0);
    }
  }
  const gda::cli::platform::Termination termination =
      gda::cli::platform::process_terminate(target_instance.pid, !force);
  bool gone = !gda::cli::platform::process_is_alive(target_instance.pid);
  const std::int64_t deadline = gda::cli::platform::clock_monotonic_millis() + wait_seconds * 1000;
  while (!gone && gda::cli::platform::clock_monotonic_millis() < deadline) {
    gda::cli::platform::sleep_millis(100);
    gone = !gda::cli::platform::process_is_alive(target_instance.pid);
  }
  const std::string method = force ? "force" : "graceful";
  if (!gone) {
    return report_failure(context, "editor.stop",
                          "instance " + target_instance.id + " (pid " +
                              std::to_string(target_instance.pid) + ") still alive after " +
                              std::to_string(wait_seconds) + "s",
                          "Close the editor, or retry with --force-stop after saving your work.", 2, false,
                          false);
  }
  remove_registry_entry(context, target_instance.id);
  JsonValue payload = JsonValue::object();
  payload.set("ok", JsonValue::boolean(true));
  payload.set("stopped", JsonValue::boolean(true));
  payload.set("method", JsonValue::string(method));
  payload.set("id", JsonValue::string(target_instance.id));
  payload.set("pid", JsonValue::number(static_cast<double>(target_instance.pid)));
  payload.set("project", JsonValue::string(target_instance.project));
  if (!termination.detail.empty()) payload.set("stop_signal", JsonValue::string(termination.detail));
  write_payload(context, std::move(payload), "editor.stop", true);
  return 0;
}

int restart_editor(const CommandContext& context) {
  if (!has_selector(context)) return restart_usage();
  std::string error;
  StopTarget previous;
  if (!resolve_stop_target(context, previous, error) || !previous.found) {
    return report_failure(context, "editor.restart",
                          error.empty() ? std::string("no running Godot Autopilot instance matches the selector")
                                        : error,
                          "Run 'gda editor list' and pass --id.", 2, false, false);
  }
  const spec::OptionsView& options = *context.options;
  int wait_seconds = kDefaultStopWaitSeconds;
  const int parsed = parse_wait(options, kDefaultStopWaitSeconds, error);
  if (parsed < 0) return report_failure(context, "editor.restart", error, std::string(), 3, false, false);
  wait_seconds = parsed;
  const bool force = options.option_boolean("force") || options.option_boolean("--force-stop") ||
                     previous.headless;
  gda::cli::platform::process_terminate(previous.pid, !force);
  bool gone = !gda::cli::platform::process_is_alive(previous.pid);
  const std::int64_t deadline = gda::cli::platform::clock_monotonic_millis() + wait_seconds * 1000;
  while (!gone && gda::cli::platform::clock_monotonic_millis() < deadline) {
    gda::cli::platform::sleep_millis(100);
    gone = !gda::cli::platform::process_is_alive(previous.pid);
  }
  if (!gone) {
    return report_failure(context, "editor.restart",
                          "instance " + previous.id + " (pid " + std::to_string(previous.pid) +
                              ") is still running after " + std::to_string(wait_seconds) +
                              "s; refusing to start a replacement to avoid two editors on the same project",
                          "Close the editor, or retry with --force-stop after saving your work.", 2, false,
                          false);
  }
  remove_registry_entry(context, previous.id);
  return start_editor(context);
}

}  // namespace app
}  // namespace cli
}  // namespace gda
