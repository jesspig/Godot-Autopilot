#include <version.hpp>

#include "app/commands/install.hpp"
#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/archive/download.hpp"
#include "services/archive/zip.hpp"
#include "services/crypto/sha256.hpp"
#include "services/skills/asset.hpp"
#include "services/skills/install.hpp"
#include "services/store/cache.hpp"
#include "services/update/apply.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

namespace skills = gda::cli::services::skills;
namespace store = gda::cli::services::store;

constexpr char kTargetsMessage[] = "update requires cli, skills, plugin, or all";

std::string platform_key();

bool is_zip_name(const std::string& name) {
  return name.size() > 4 && name.compare(name.size() - 4, 4, ".zip") == 0;
}

bool cli_manifest_valid(const store::CacheManifest& manifest) {
  return manifest.artifact == "cli" && manifest.source == "github" &&
         is_zip_name(manifest.asset) && manifest.sha256.size() == 64 &&
         (manifest.platform.empty() || manifest.platform == platform_key());
}

bool version_newer(const std::string& left, const std::string& right) {
  if (right.empty()) return true;
  std::vector<int> a = {0, 0, 0};
  std::vector<int> b = {0, 0, 0};
  std::size_t ai = 0;
  std::size_t bi = 0;
  for (char ch : left) {
    if (ch >= '0' && ch <= '9' && ai < 3) a[ai] = a[ai] * 10 + (ch - '0');
    else if (ch == '.') ++ai;
  }
  for (char ch : right) {
    if (ch >= '0' && ch <= '9' && bi < 3) b[bi] = b[bi] * 10 + (ch - '0');
    else if (ch == '.') ++bi;
  }
  for (int index = 0; index < 3; ++index) {
    if (a[index] != b[index]) return a[index] > b[index];
  }
  return false;
}

const store::CacheManifest* select_cached_cli(const std::vector<store::CacheManifest>& manifests) {
  const store::CacheManifest* best = nullptr;
  for (const store::CacheManifest& manifest : manifests) {
    if (!cli_manifest_valid(manifest)) continue;
    if (best == nullptr || version_newer(manifest.version, best->version)) best = &manifest;
  }
  return best;
}
std::string platform_key() {
  if (gda::cli::platform::path_separator() == '\\') return "windows-x64";
  return "linux-x64";
}

JsonValue update_check_payload(const CommandContext& context) {
  const std::vector<store::CacheManifest> manifests = store::list_cache_manifests(context.plugin_root);
  std::string cached_cli_version;
  std::string cached_cli_source;
  const store::CacheManifest* selected = select_cached_cli(manifests);
  if (selected != nullptr) {
    cached_cli_version = selected->version;
    cached_cli_source = selected->source;
  }
  const std::string root = skills::resolve_skills_root(context.cwd);
  skills::SkillAsset asset;
  std::string error;
  skills::load_skill_asset(root, asset, error);
  const std::string target = gda::cli::platform::path_join(
      gda::cli::platform::path_join(gda::cli::platform::env_home_directory(), ".agents"), "skills");
  skills::Verification verification;
  skills::verify_installed(target, verification);

  JsonValue payload = JsonValue::object();
  payload.set("schema_version", JsonValue::number(1));
  payload.set("cli_version", JsonValue::string(GDA_VERSION));
  payload.set("platform", JsonValue::string(platform_key()));
  payload.set("cached_cli", cached_cli_version.empty() ? JsonValue::null_value()
                                                       : JsonValue::string(cached_cli_version));
  payload.set("cached_source", cached_cli_source.empty() ? JsonValue::null_value()
                                                         : JsonValue::string(cached_cli_source));
  JsonValue skills_status = JsonValue::object();
  skills_status.set("asset_version", JsonValue::string(asset.version));
  skills_status.set("cache_version", JsonValue::null_value());
  skills_status.set("cache_matches_asset", JsonValue::boolean(false));
  skills_status.set("installed_version",
                    verification.has_version ? JsonValue::string(verification.version) : JsonValue::null_value());
  skills_status.set("installed_ok", JsonValue::boolean(verification.ok));
  skills_status.set("installed_reason", JsonValue::string(verification.reason));
  payload.set("skills", std::move(skills_status));
  payload.set("result_path",
              JsonValue::string(gda::cli::platform::path_join(store::cache_root(context.plugin_root),
                                                              "update-result.json")));
  return payload;
}

JsonValue result_item(const std::string& artifact, bool ok, const std::string& error) {
  JsonValue item = JsonValue::object();
  item.set("artifact", JsonValue::string(artifact));
  item.set("from", JsonValue::string(GDA_VERSION));
  item.set("to", JsonValue::string(""));
  item.set("source", JsonValue::string("cache"));
  item.set("ok", JsonValue::boolean(ok));
  item.set("action", JsonValue::string(ok ? "updated" : "failed"));
  item.set("error", JsonValue::string(error));
  return item;
}

bool update_cli(const CommandContext& context, std::string& error) {
  error.clear();
  std::string executable;
  if (!gda::cli::platform::process_executable_path(executable)) {
    error = "cannot determine the current executable path";
    return false;
  }
  std::string name = gda::cli::platform::path_filename(executable);
  for (char& ch : name) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  if (name.rfind("gda", 0) != 0) {
    error = "gda update requires the compiled gda binary; the current process is not a gda executable.";
    return false;
  }
  const std::vector<store::CacheManifest> manifests = store::list_cache_manifests(context.plugin_root);
  const store::CacheManifest* latest = select_cached_cli(manifests);
  if (latest == nullptr) {
    error = "no cached CLI binary is available for update.";
    return false;
  }
  const std::string asset = gda::cli::platform::path_join(
      gda::cli::platform::path_join(gda::cli::platform::path_join(store::cache_root(context.plugin_root), "cli"),
                                   latest->version),
      latest->asset);
  std::string verify_error;
  if (!gda::cli::services::archive::verify_file_sha256(asset, latest->sha256, verify_error)) {
    error = "cached CLI archive failed integrity check: " + verify_error;
    return false;
  }
  if (latest->asset.size() < 4 || latest->asset.compare(latest->asset.size() - 4, 4, ".zip") != 0) {
    error = "no cached CLI binary is available for update.";
    return false;
  }
  const std::string scratch = gda::cli::platform::path_join(
      gda::cli::platform::path_join(store::cache_root(context.plugin_root), "cli-update-" +
                                                                             std::to_string(gda::cli::platform::process_current_pid())),
      "unpacked");
  std::string archive_error;
  std::string bytes;
  if (!gda::cli::platform::fs_read_file(asset, bytes, archive_error) ||
      !gda::cli::services::archive::extract_zip(bytes, scratch, archive_error)) {
    error = "cannot unpack the cached CLI archive: " + archive_error;
    return false;
  }
  const std::string wanted = gda::cli::platform::path_separator() == '\\' ? "gda.exe" : "gda";
  std::string found;
  std::vector<std::string> pending = {scratch};
  while (!pending.empty() && found.empty()) {
    const std::string directory = pending.back();
    pending.pop_back();
    std::vector<std::string> entries;
    std::string list_error;
    if (!gda::cli::platform::fs_list_directory(directory, entries, list_error)) continue;
    for (const std::string& entry : entries) {
      const std::string full = gda::cli::platform::path_join(directory, entry);
      if (gda::cli::platform::fs_is_directory(full)) {
        pending.push_back(full);
        continue;
      }
      if (entry == wanted) {
        found = full;
        break;
      }
    }
  }
  if (found.empty()) {
    error = "no cached CLI binary is available for update.";
    return false;
  }
  gda::cli::platform::ProcessLaunch launch;
  launch.executable = found;
  launch.arguments = {"--apply-update", "--source", found, "--target", executable, "--parent-pid",
                      std::to_string(gda::cli::platform::process_current_pid()), "--expected-version",
                      latest->version};
  const gda::cli::platform::ProcessStart started = gda::cli::platform::process_launch(launch);
  if (!started.started) {
    error = "cannot launch the cached CLI binary: " + started.error;
    return false;
  }
  return true;
}

JsonValue string_array(const std::vector<std::string>& values) {
  JsonValue array = JsonValue::array();
  for (const std::string& value : values) array.push(JsonValue::string(value));
  return array;
}

}  // namespace

int update_run(const CommandContext& context) {
  const std::vector<std::string>& positional = context.options->positionals();
  const std::string target = positional.empty() ? std::string() : positional[0];
  if (target != "cli" && target != "skills" && target != "plugin" && target != "all") {
    return report_failure(context, "update", kTargetsMessage, std::string(), 3, false, false);
  }
  if (context.options->boolean("--check") || context.options->boolean("check")) {
    write_payload(context, update_check_payload(context), "update", true);
    return 0;
  }

  std::vector<std::string> targets;
  if (target == "all") {
    targets = {"skills", "plugin", "cli"};
  } else {
    targets.push_back(target);
  }
  JsonValue results = JsonValue::array();
  bool ok = true;
  for (const std::string& item : targets) {
    if (item == "skills") {
      const int code = install_skills(context);
      const bool item_ok = code == 0;
      ok = ok && item_ok;
      results.push(result_item("skills", item_ok, item_ok ? std::string() : std::string("skills install failed")));
      if (!item_ok) break;
      continue;
    }
    if (item == "plugin") {
      const int code = install_plugin(context);
      const bool item_ok = code == 0;
      ok = ok && item_ok;
      results.push(result_item("plugin", item_ok, item_ok ? std::string() : std::string("plugin install failed")));
      if (!item_ok) break;
      continue;
    }
    std::string cli_error;
    const bool cli_ok = update_cli(context, cli_error);
    ok = ok && cli_ok;
    results.push(result_item("cli", cli_ok, cli_ok ? std::string() : cli_error));
    break;
  }

  JsonValue payload = JsonValue::object();
  payload.set("schema_version", JsonValue::number(1));
  payload.set("ok", JsonValue::boolean(ok));
  payload.set("targets", string_array(targets));
  payload.set("results", std::move(results));
  write_payload(context, std::move(payload), "update", true);
  return ok ? 0 : 1;
}

}  // namespace app
}  // namespace cli
}  // namespace gda