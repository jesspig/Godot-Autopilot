#include "app/commands/install.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include <version.hpp>

#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/archive/download.hpp"
#include "services/archive/release_asset.hpp"
#include "services/archive/zip.hpp"
#include "services/skills/asset.hpp"
#include "services/skills/install.hpp"
#include "services/store/cache.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

namespace skills = gda::cli::services::skills;
namespace archive = gda::cli::services::archive;
namespace store = gda::cli::services::store;

std::string default_target() {
  return gda::cli::platform::path_join(
      gda::cli::platform::path_join(gda::cli::platform::env_home_directory(), ".agents"), "skills");
}

JsonValue string_array(const std::vector<std::string>& values) {
  JsonValue array = JsonValue::array();
  for (const std::string& value : values) array.push(JsonValue::string(value));
  return array;
}

bool parse_source(std::string_view text, std::string& out, std::string& error) {
  const std::string value(text);
  if (value.empty() || value == "auto") {
    out = "auto";
    return true;
  }
  if (value == "builtin" || value == "online" || value == "cache" || value == "offline") {
    out = value;
    return true;
  }
  error = "--source must be auto, builtin, cache, or online, got: " + value;
  return false;
}

std::vector<long long> version_parts(const std::string& version) {
  std::vector<long long> parts;
  long long current = 0;
  bool has_digits = false;
  for (const char ch : version) {
    if (ch >= '0' && ch <= '9') {
      current = current * 10 + (ch - '0');
      has_digits = true;
      continue;
    }
    if (has_digits) {
      parts.push_back(current);
      current = 0;
      has_digits = false;
    }
  }
  if (has_digits) parts.push_back(current);
  return parts;
}

bool version_less(const std::string& left, const std::string& right) {
  const std::vector<long long> a = version_parts(left);
  const std::vector<long long> b = version_parts(right);
  const std::size_t count = a.size() < b.size() ? a.size() : b.size();
  for (std::size_t index = 0; index < count; ++index) {
    if (a[index] != b[index]) return a[index] < b[index];
  }
  return a.size() < b.size();
}

std::string normalize_archive_path(const std::string& relative) {
  std::string path = relative;
  for (char& ch : path) {
    if (ch == '\\') ch = '/';
  }
  while (!path.empty() && path.front() == '/') path.erase(0, 1);
  const std::string prefix = "skills/";
  if (path.compare(0, prefix.size(), prefix) == 0) path = path.substr(prefix.size());
  return path;
}

bool load_archive_files(const std::string& zip_path, const std::string& work_dir, std::vector<skills::SkillFile>& out,
                        std::string& error) {
  std::string bytes;
  if (!gda::cli::platform::fs_read_file(zip_path, bytes, error)) return false;
  const std::string unpacked = gda::cli::platform::path_join(work_dir, "unpacked");
  if (!archive::extract_zip(bytes, unpacked, error)) return false;
  std::vector<skills::SkillFile> raw;
  if (!skills::collect_tree_files(unpacked, raw, error)) return false;
  out.clear();
  for (const skills::SkillFile& file : raw) {
    const std::string relative = normalize_archive_path(file.relative);
    if (relative.empty() || relative == "manifest.json") continue;
    if (relative.find('/') == std::string::npos) continue;
    skills::SkillFile normalized;
    normalized.relative = relative;
    normalized.content = file.content;
    out.push_back(std::move(normalized));
  }
  if (out.empty()) {
    error = "the skills archive contains no skill books";
    return false;
  }
  return true;
}

bool load_online_files(const std::string& cache_root, std::vector<skills::SkillFile>& out, std::string& error) {
  const std::string temp =
      gda::cli::platform::path_join(cache_root, "skills-online-" + std::to_string(gda::cli::platform::process_current_pid()));
  std::string remove_error;
  gda::cli::platform::fs_remove_tree(temp, remove_error);
  if (!gda::cli::platform::fs_make_directories(temp, error)) return false;
  archive::ReleaseAsset asset;
  if (!archive::download_release_asset("skills.zip", GDA_VERSION, temp, asset, error)) {
    gda::cli::platform::fs_remove_tree(temp, remove_error);
    return false;
  }
  const bool ok = load_archive_files(asset.path, temp, out, error);
  gda::cli::platform::fs_remove_tree(temp, remove_error);
  return ok;
}

bool load_cache_files(const std::string& plugin_root, std::vector<skills::SkillFile>& out,
                      std::string& cache_version, std::string& error) {
  const store::CacheManifest* latest = nullptr;
  const std::vector<store::CacheManifest> manifests = store::list_cache_manifests(plugin_root);
  for (const store::CacheManifest& manifest : manifests) {
    if (manifest.artifact != "skills") continue;
    if (latest == nullptr || version_less(latest->version, manifest.version)) latest = &manifest;
  }
  if (latest == nullptr) {
    error = "no cached skills archive is available.";
    return false;
  }
  const std::string cache_root = store::cache_root(plugin_root);
  const std::string zip = gda::cli::platform::path_join(
      gda::cli::platform::path_join(gda::cli::platform::path_join(cache_root, "skills"), latest->version),
      latest->asset);
  if (!latest->sha256.empty()) {
    std::string verify_error;
    if (!archive::verify_file_sha256(zip, latest->sha256, verify_error)) {
      error = "cached skills archive failed integrity check: " + verify_error;
      return false;
    }
  }
  const std::string temp = gda::cli::platform::path_join(
      cache_root, "skills-cache-" + std::to_string(gda::cli::platform::process_current_pid()));
  std::string remove_error;
  gda::cli::platform::fs_remove_tree(temp, remove_error);
  if (!gda::cli::platform::fs_make_directories(temp, error)) return false;
  const bool ok = load_archive_files(zip, temp, out, error);
  gda::cli::platform::fs_remove_tree(temp, remove_error);
  if (ok) cache_version = latest->version;
  return ok;
}

}  // namespace

int install_skills(const CommandContext& context) {
  const spec::OptionsView& options = *context.options;
  std::string source_text;
  std::string error;
  options.option_text("sourceText", source_text);
  std::string source;
  if (!parse_source(source_text, source, error)) {
    return report_failure(context, "install.skills", error, std::string(), 3, false, false);
  }
  if (options.option_boolean("offline")) source = "offline";

  const std::string root = skills::resolve_skills_root(context.cwd);
  skills::SkillAsset builtin;
  std::string builtin_error;
  const bool builtin_ok = skills::load_skill_asset(root, builtin, builtin_error);

  std::vector<skills::SkillFile> files;
  std::string origin = source;
  std::string cache_version;
  const std::string cache_root = store::cache_root(context.plugin_root);
  if (source == "online" || source == "auto") {
    std::string online_error;
    if (load_online_files(cache_root, files, online_error)) {
      origin = "online";
    } else if (source == "online") {
      return report_failure(context, "install.skills", online_error, std::string(), 2, false, false);
    }
  }
  if (files.empty() && (source == "cache" || source == "auto" || source == "offline")) {
    std::string cache_error;
    if (load_cache_files(context.plugin_root, files, cache_version, cache_error)) {
      origin = "cache";
    } else if (source == "cache") {
      return report_failure(context, "install.skills", cache_error, std::string(), 2, false, false);
    }
  }
  if (files.empty() && (source == "builtin" || source == "auto" || source == "offline")) {
    if (!builtin_ok) {
      return report_failure(context, "install.skills", "the builtin skills archive is unavailable.",
                            builtin_error.empty() ? "Use --source online or --source cache." : builtin_error, 2,
                            false, false);
    }
    files = builtin.files;
    origin = "builtin";
  }
  if (files.empty()) {
    return report_failure(context, "install.skills", "no skills source is available (online, cache, builtin).",
                          std::string(), 2, false, false);
  }

  const std::string asset_version = builtin_ok ? builtin.version : std::string(GDA_VERSION);
  const std::string tree_digest = skills::skill_tree_digest(files);
  const std::string version = origin == "cache" && !cache_version.empty() ? cache_version : asset_version;
  const std::string digest =
      (origin == "builtin" || (builtin_ok && version == asset_version))
          ? (builtin_ok ? builtin.content_digest : skills::skill_content_digest(version, tree_digest))
          : skills::skill_content_digest(version, tree_digest);

  std::string target_text;
  const std::string target = options.option_text("pathText", target_text) && !target_text.empty()
                                 ? gda::cli::platform::path_absolute(target_text)
                                 : default_target();
  const bool force = options.option_boolean("force") || options.option_boolean("--force-install");
  const bool prune = options.option_boolean("--prune");

  skills::SkillAsset asset;
  asset.version = version;
  asset.content_digest = digest;
  asset.tree_digest = tree_digest;
  asset.files = files;

  skills::InstallPlan plan;
  if (!skills::plan_install(target, asset, force, prune, plan, error)) {
    return report_failure(context, "install.skills", error, std::string(), 2, false, false);
  }
  skills::InstallResult applied;
  if (!skills::apply_install(plan, asset, applied)) {
    return report_failure(context, "install.skills", "skills sync failed: " + applied.error,
                          applied.rolled_back ? "The previous installation was preserved. Pass --force to overwrite "
                                                "managed files."
                                              : "Run 'gda skills sync --force' to repair.",
                          2, false, false);
  }

  JsonValue payload = JsonValue::object();
  payload.set("ok", JsonValue::boolean(true));
  payload.set("artifact", JsonValue::string("skills"));
  payload.set("version", JsonValue::string(version));
  payload.set("asset_version", JsonValue::string(asset_version));
  payload.set("content_digest", JsonValue::string(digest));
  payload.set("tree_digest", JsonValue::string(tree_digest));
  payload.set("origin", JsonValue::string(origin));
  payload.set("target", JsonValue::string(target));
  payload.set("files", JsonValue::number(static_cast<double>(files.size())));
  payload.set("skills", string_array(plan.managed_books));
  payload.set("stale", string_array(plan.stale));
  payload.set("removed", string_array(applied.retired_removed));
  payload.set("preserved", string_array(plan.preserved));
  payload.set("cache_version", cache_version.empty() ? JsonValue::null_value() : JsonValue::string(cache_version));
  payload.set("cache_version_matches_asset",
              cache_version.empty() ? JsonValue::null_value()
                                    : JsonValue::boolean(cache_version == asset_version));
  JsonValue sync = JsonValue::object();
  sync.set("written", string_array(applied.written));
  sync.set("deleted", string_array(applied.deleted));
  sync.set("rolled_back", JsonValue::boolean(applied.rolled_back));
  payload.set("sync", std::move(sync));
  write_payload(context, std::move(payload), "install", true);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
