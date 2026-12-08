#include "services/store/cache.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/lock.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"

namespace gda {
namespace cli {
namespace services {
namespace store {
namespace {

using gda::cli::model::JsonValue;

constexpr char kLockName[] = "cache.lock";
constexpr std::int64_t kLockTimeoutMillis = 2000;
constexpr std::int64_t kLockStaleMillis = 10000;

const JsonValue* member(const JsonValue& value, std::string_view key) {
  if (!value.is_object()) return nullptr;
  return value.find(key);
}

std::string string_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

double number_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_number()) return 0.0;
  return field->as_number();
}

bool bool_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = member(value, key);
  return field != nullptr && field->is_boolean() && field->as_boolean();
}

bool parse_manifest(const std::string& text, CacheManifest& out) {
  JsonValue document;
  std::string error;
  if (!gda::cli::model::parse_json(text, document, error) || !document.is_object()) return false;
  const std::string artifact = string_member(document, "artifact");
  const std::string version = string_member(document, "version");
  if (artifact != "cli" && artifact != "plugin" && artifact != "skills") return false;
  if (version.empty()) return false;
  out.artifact = artifact;
  out.version = version;
  out.source = string_member(document, "source");
  out.asset = string_member(document, "asset");
  out.sha256 = string_member(document, "sha256");
  out.platform = string_member(document, "platform");
  out.lang = string_member(document, "lang");
  out.fetched_at = string_member(document, "fetched_at");
  out.size = number_member(document, "size");
  out.builtin = bool_member(document, "builtin");
  return true;
}

JsonValue manifest_json(const CacheManifest& manifest) {
  JsonValue value = JsonValue::object();
  value.set("artifact", JsonValue::string(manifest.artifact));
  value.set("version", JsonValue::string(manifest.version));
  value.set("source", JsonValue::string(manifest.source));
  value.set("asset", JsonValue::string(manifest.asset));
  value.set("sha256", JsonValue::string(manifest.sha256));
  value.set("size", JsonValue::number(manifest.size));
  value.set("platform", JsonValue::string(manifest.platform));
  value.set("lang", JsonValue::string(manifest.lang));
  value.set("fetched_at", JsonValue::string(manifest.fetched_at));
  value.set("builtin", JsonValue::boolean(manifest.builtin));
  return value;
}

void accumulate(const std::string& directory, int& removed, double& bytes) {
  std::vector<std::string> entries;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(directory, entries, error)) return;
  for (const std::string& entry : entries) {
    const std::string full = gda::cli::platform::path_join(directory, entry);
    if (gda::cli::platform::fs_is_directory(full)) {
      accumulate(full, removed, bytes);
      continue;
    }
    std::int64_t modified = 0;
    (void)modified;
    ++removed;
    std::string text;
    if (gda::cli::platform::fs_read_file(full, text, error)) bytes += static_cast<double>(text.size());
  }
}

}  // namespace

std::string cache_root(const std::string& plugin_root) {
  return gda::cli::platform::path_join(plugin_root, "cache");
}

std::string cache_manifest_dir(const std::string& plugin_root) {
  return gda::cli::platform::path_join(cache_root(plugin_root), "manifests");
}

std::string cache_manifest_path(const std::string& plugin_root, const CacheManifest& manifest) {
  const std::string suffix = manifest.artifact == "skills" ? "-" + manifest.lang : std::string();
  return gda::cli::platform::path_join(cache_manifest_dir(plugin_root),
                                       manifest.artifact + "-" + manifest.version + suffix + ".json");
}

std::vector<CacheManifest> list_cache_manifests(const std::string& plugin_root) {
  std::vector<CacheManifest> manifests;
  std::vector<std::string> files;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(cache_manifest_dir(plugin_root), files, error)) return manifests;
  for (const std::string& name : files) {
    if (name.size() < 5 || name.compare(name.size() - 5, 5, ".json") != 0) continue;
    std::string text;
    if (!gda::cli::platform::fs_read_file(gda::cli::platform::path_join(cache_manifest_dir(plugin_root), name),
                                         text, error)) {
      continue;
    }
    CacheManifest manifest;
    if (!parse_manifest(text, manifest)) continue;
    manifests.push_back(manifest);
  }
  std::sort(manifests.begin(), manifests.end(), [](const CacheManifest& left, const CacheManifest& right) {
    if (left.artifact != right.artifact) return left.artifact < right.artifact;
    return left.fetched_at > right.fetched_at;
  });
  return manifests;
}

bool write_cache_manifest(const std::string& plugin_root, const CacheManifest& manifest, std::string& error) {
  const std::string directory = cache_manifest_dir(plugin_root);
  if (!gda::cli::platform::fs_make_directories(directory, error)) return false;
  const gda::cli::platform::LockAttempt lock = gda::cli::platform::lock_acquire(
      gda::cli::platform::path_join(cache_root(plugin_root), kLockName), kLockTimeoutMillis, kLockStaleMillis);
  if (lock.outcome != gda::cli::platform::LockOutcome::Acquired) {
    error = lock.outcome == gda::cli::platform::LockOutcome::Busy ? "cache lock busy" : lock.error;
    return false;
  }
  const std::string target = cache_manifest_path(plugin_root, manifest);
  std::string text = manifest_json(manifest).dump_pretty();
  text.push_back('\n');
  const std::string temp = target + "." + std::to_string(gda::cli::platform::process_current_pid()) + ".tmp";
  const bool written = gda::cli::platform::fs_write_file(temp, text, error) &&
                       gda::cli::platform::fs_replace_file(temp, target, error);
  gda::cli::platform::lock_release(
      gda::cli::platform::path_join(cache_root(plugin_root), kLockName));
  return written;
}

CacheCleanResult clean_cache(const std::string& plugin_root) {
  CacheCleanResult result;
  const std::string root = cache_root(plugin_root);
  accumulate(root, result.removed, result.bytes);
  std::string error;
  gda::cli::platform::fs_remove_tree(root, error);
  return result;
}

}  // namespace store
}  // namespace services
}  // namespace cli
}  // namespace gda
