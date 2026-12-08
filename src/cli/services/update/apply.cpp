#include "services/update/apply.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include <version.hpp>

#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/crypto/sha256.hpp"
#include "services/docs/engine.hpp"

namespace gda {
namespace cli {
namespace services {
namespace update {
namespace {

using gda::cli::model::JsonValue;

constexpr std::int64_t kParentWaitMillis = 60000;

std::string iso_now() { return gda::cli::platform::clock_format_iso_millis(gda::cli::platform::clock_now_millis()); }

std::string normalize_key(std::string_view path) {
  return gda::cli::platform::path_key(gda::cli::platform::path_absolute(path));
}

JsonValue result_document(bool ok, bool rolled_back, const std::string& reason, const std::string& error,
                          const std::string& expected) {
  JsonValue document = JsonValue::object();
  document.set("schema_version", JsonValue::number(1));
  document.set("started_at", JsonValue::string(iso_now()));
  document.set("finished_at", JsonValue::string(iso_now()));
  JsonValue targets = JsonValue::array();
  targets.push(JsonValue::string("cli"));
  document.set("targets", std::move(targets));
  JsonValue results = JsonValue::array();
  JsonValue item = JsonValue::object();
  item.set("artifact", JsonValue::string("cli"));
  item.set("from", JsonValue::string(GDA_VERSION));
  item.set("to", JsonValue::string(expected));
  item.set("source", JsonValue::string("cache"));
  item.set("ok", JsonValue::boolean(ok));
  item.set("action", JsonValue::string(ok ? "updated" : (rolled_back ? "rolled_back" : "failed")));
  item.set("error", JsonValue::string(error));
  results.push(std::move(item));
  document.set("results", std::move(results));
  JsonValue rollback = JsonValue::object();
  rollback.set("performed", JsonValue::boolean(rolled_back));
  rollback.set("reason", JsonValue::string(reason));
  document.set("rollback", std::move(rollback));
  JsonValue restart = JsonValue::object();
  restart.set("exit_requested", JsonValue::boolean(false));
  restart.set("exit_code", JsonValue::number(0));
  document.set("cli_restart", std::move(restart));
  return document;
}

void write_result(const std::string& plugin_root, const JsonValue& document) {
  const std::string directory = gda::cli::platform::path_join(plugin_root, "cache");
  std::string error;
  if (!gda::cli::platform::fs_make_directories(directory, error)) return;
  const std::string target = update_result_path(plugin_root);
  const std::string temp = target + "." + std::to_string(gda::cli::platform::process_current_pid()) + ".tmp";
  std::string text = document.dump_pretty();
  text.push_back('\n');
  if (!gda::cli::platform::fs_write_file(temp, text, error)) return;
  gda::cli::platform::fs_replace_file(temp, target, error);
}

bool wait_for_parent(std::int64_t parent_pid) {
  if (parent_pid <= 0) return true;
  const std::int64_t deadline = gda::cli::platform::clock_monotonic_millis() + kParentWaitMillis;
  while (gda::cli::platform::process_is_alive(parent_pid)) {
    if (gda::cli::platform::clock_monotonic_millis() >= deadline) {
      gda::cli::platform::process_terminate(parent_pid, false);
      break;
    }
    gda::cli::platform::sleep_millis(50);
  }
  return true;
}

bool verify_binary(const std::string& path, const std::string& expected, std::string& error) {
  gda::cli::services::docs::ApiHeader version;
  if (!gda::cli::services::docs::read_godot_version(path, version, error)) {
    error = "updated binary failed --version: " + error;
    return false;
  }
  const std::string reported = version.has_full_name ? version.full_name : std::to_string(version.major);
  if (reported.find(expected) == std::string::npos) {
    error = "updated binary reports '" + reported + "', expected " + expected;
    return false;
  }
  return true;
}

}  // namespace

std::string update_result_path(const std::string& plugin_root) {
  return gda::cli::platform::path_join(gda::cli::platform::path_join(plugin_root, "cache"), "update-result.json");
}

bool parse_apply_flags(const std::vector<std::string>& args, ApplyFlags& out, std::string& error) {
  out = ApplyFlags();
  error.clear();
  for (std::size_t index = 0; index < args.size(); ++index) {
    const std::string& token = args[index];
    const auto value = [&args, &index, &token](const std::string& name, std::string& target) -> bool {
      if (token.rfind(name + "=", 0) == 0) {
        target = token.substr(name.size() + 1);
        return true;
      }
      if (token == name && index + 1 < args.size()) {
        target = args[index + 1];
        ++index;
        return true;
      }
      return false;
    };
    if (value("--source", out.source)) continue;
    if (value("--target", out.target)) continue;
    if (value("--expected-version", out.expected_version)) continue;
    if (value("--log", out.log_path)) continue;
    std::string parent;
    if (value("--parent-pid", parent)) {
      out.parent_pid = std::atoll(parent.c_str());
      continue;
    }
    if (token == "--skip-verify") {
      out.skip_verify = true;
      continue;
    }
    error = "unknown apply-update flag: " + token;
    return false;
  }
  return true;
}

int cleanup_stale_update_artifacts(const std::string& target, std::vector<std::string>& removed) {
  removed.clear();
  const std::string directory = gda::cli::platform::path_parent(target);
  const std::string name = gda::cli::platform::path_filename(target);
  std::vector<std::string> entries;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(directory, entries, error)) return 0;
  for (const std::string& entry : entries) {
    const bool stale_new = entry.rfind("." + name + "-new-", 0) == 0 || entry.rfind(".gda-new-", 0) == 0;
    const bool stale_old = entry.rfind(name + ".old-", 0) == 0;
    if (!stale_new && !stale_old) continue;
    const std::string path = gda::cli::platform::path_join(directory, entry);
    if (stale_new) {
      std::string remove_error;
      if (gda::cli::platform::fs_remove_file(path, remove_error)) removed.push_back(entry);
      continue;
    }
    const std::string suffix = entry.substr(name.size() + 6);
    bool digits = !suffix.empty();
    for (const char ch : suffix) {
      if (ch < '0' || ch > '9') digits = false;
    }
    if (!digits) continue;
    std::string remove_error;
    if (gda::cli::platform::fs_remove_file(path, remove_error)) removed.push_back(entry);
  }
  return static_cast<int>(removed.size());
}

int cleanup_stale_new_files(const std::string& target) {
  const std::string directory = gda::cli::platform::path_parent(target);
  const std::string name = gda::cli::platform::path_filename(target);
  std::vector<std::string> entries;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(directory, entries, error)) return 0;
  int removed = 0;
  for (const std::string& entry : entries) {
    if (entry.rfind("." + name + "-new-", 0) != 0) continue;
    std::string remove_error;
    if (gda::cli::platform::fs_remove_file(gda::cli::platform::path_join(directory, entry), remove_error)) {
      ++removed;
    }
  }
  return removed;
}

int apply_update(const ApplyFlags& flags, const std::string& plugin_root,
                 const std::string& current_executable, std::int64_t parent_pid) {
  const std::int64_t effective_parent = parent_pid > 0 ? parent_pid : flags.parent_pid;
  if (flags.source.empty() || flags.target.empty() || flags.expected_version.empty()) {
    write_result(plugin_root,
                 result_document(false, false, "", "apply-update requires --source, --target, and "
                                                   "--expected-version",
                                 flags.expected_version));
    return 2;
  }
  if (flags.skip_verify) {
    write_result(plugin_root, result_document(false, false, "",
                                              "--skip-verify is not allowed; the updated binary must be verified",
                                              flags.expected_version));
    return 2;
  }
  if (normalize_key(flags.target) != normalize_key(current_executable)) {
    write_result(plugin_root, result_document(false, false, "",
                                              "--target must be the currently running gda executable",
                                              flags.expected_version));
    return 2;
  }
  if (parent_pid == 0 && flags.parent_pid > 0 &&
      flags.parent_pid != gda::cli::platform::process_parent_pid()) {
    write_result(plugin_root, result_document(false, false,
                                              "", "--parent-pid does not match the parent process of apply-update",
                                              flags.expected_version));
    return 2;
  }
  wait_for_parent(effective_parent);

  const std::string directory = gda::cli::platform::path_parent(flags.target);
  const std::string temp = gda::cli::platform::path_join(
      directory, "." + gda::cli::platform::path_filename(flags.target) + "-new-" +
                     std::to_string(gda::cli::platform::process_current_pid()));
  const std::string backup =
      flags.target + ".old-" + std::to_string(gda::cli::platform::clock_now_millis());
  std::string error;
  std::string bytes;
  if (!gda::cli::platform::fs_make_directories(directory, error) ||
      !gda::cli::platform::fs_read_file(flags.source, bytes, error) ||
      !gda::cli::platform::fs_write_file(temp, bytes, error) ||
      !gda::cli::platform::fs_make_executable(temp, error)) {
    write_result(plugin_root, result_document(false, false, "", error, flags.expected_version));
    return 1;
  }
  const bool had_target = gda::cli::platform::fs_exists(flags.target);
  if (had_target && !gda::cli::platform::fs_replace_file_with_backup(temp, flags.target, backup, error)) {
    write_result(plugin_root, result_document(false, false, "", error, flags.expected_version));
    return 1;
  }
  if (!had_target && !gda::cli::platform::fs_rename(temp, flags.target, error)) {
    write_result(plugin_root, result_document(false, false, "", error, flags.expected_version));
    return 1;
  }
  std::string verify_error;
  if (!verify_binary(flags.target, flags.expected_version, verify_error)) {
    if (had_target && gda::cli::platform::fs_exists(backup)) {
      std::string restore_error;
      gda::cli::platform::fs_remove_file(flags.target, restore_error);
      gda::cli::platform::fs_rename(backup, flags.target, restore_error);
    }
    write_result(plugin_root, result_document(false, true, verify_error, verify_error, flags.expected_version));
    return 1;
  }
  std::string remove_error;
  gda::cli::platform::fs_remove_file(backup, remove_error);
  write_result(plugin_root, result_document(true, false, "", "", flags.expected_version));
  if (!flags.log_path.empty()) {
    std::string existing;
    std::string read_error;
    gda::cli::platform::fs_read_file(flags.log_path, existing, read_error);
    existing += "updated " + flags.target + " to " + flags.expected_version + "\n";
    std::string write_error;
    gda::cli::platform::fs_write_file(flags.log_path, existing, write_error);
  }
  return 0;
}

}  // namespace update
}  // namespace services
}  // namespace cli
}  // namespace gda
