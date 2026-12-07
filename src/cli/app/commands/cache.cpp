#include "app/commands/cache.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "app/output.hpp"
#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

struct CacheManifest {
  std::string artifact;
  std::string version;
  std::string source;
  std::string asset;
  std::string sha256;
  double size = 0.0;
  std::string platform;
  std::string lang;
  std::string fetched_at;
  bool builtin = false;
};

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
  out.size = number_member(document, "size");
  out.platform = string_member(document, "platform");
  out.lang = string_member(document, "lang");
  out.fetched_at = string_member(document, "fetched_at");
  const JsonValue* builtin = member(document, "builtin");
  out.builtin = builtin != nullptr && builtin->is_boolean() && builtin->as_boolean();
  return true;
}

std::string cache_root(const CommandContext& context) {
  return gda::cli::platform::path_join(context.plugin_root, "cache");
}

std::vector<CacheManifest> list_manifests(const CommandContext& context) {
  std::vector<CacheManifest> manifests;
  const std::string directory = gda::cli::platform::path_join(cache_root(context), "manifests");
  std::vector<std::string> files;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(directory, files, error)) return manifests;
  for (const std::string& file : files) {
    if (file.size() < 5 || file.compare(file.size() - 5, 5, ".json") != 0) continue;
    std::string text;
    if (!gda::cli::platform::fs_read_file(gda::cli::platform::path_join(directory, file), text, error)) continue;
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

}  // namespace

int cache_list(const CommandContext& context) {
  const spec::OptionsView& options = *context.options;
  std::string artifact;
  const bool has_artifact = options.option_text("artifactText", artifact);
  if (has_artifact && artifact != "cli" && artifact != "plugin" && artifact != "skills") {
    return report_failure(context, "cache", "--artifact must be one of cli, plugin, skills", std::string(), 3, false,
                          false);
  }
  const std::vector<CacheManifest> manifests = list_manifests(context);
  JsonValue payload = JsonValue::object();
  payload.set("root", JsonValue::string(cache_root(context)));
  JsonValue array = JsonValue::array();
  for (const CacheManifest& manifest : manifests) {
    if (has_artifact && manifest.artifact != artifact) continue;
    array.push(manifest_json(manifest));
  }
  payload.set("manifests", std::move(array));
  write_payload(context, std::move(payload), "cache", true);
  return 0;
}

int cache_info(const CommandContext& context) {
  const std::vector<CacheManifest> manifests = list_manifests(context);
  JsonValue by_artifact = JsonValue::object();
  std::vector<std::string> order;
  double bytes = 0.0;
  int builtin = 0;
  for (const CacheManifest& manifest : manifests) {
    if (std::find(order.begin(), order.end(), manifest.artifact) == order.end()) {
      order.push_back(manifest.artifact);
    }
    double count = 0.0;
    const JsonValue* existing = by_artifact.find(manifest.artifact);
    if (existing != nullptr) count = existing->as_number();
    by_artifact.set(manifest.artifact, JsonValue::number(count + 1));
    bytes += manifest.size;
    if (manifest.builtin) ++builtin;
  }
  JsonValue payload = JsonValue::object();
  payload.set("root", JsonValue::string(cache_root(context)));
  payload.set("manifests", JsonValue::number(static_cast<double>(manifests.size())));
  payload.set("builtin", JsonValue::number(builtin));
  payload.set("bytes", JsonValue::number(bytes));
  payload.set("by_artifact", std::move(by_artifact));
  write_payload(context, std::move(payload), "cache", true);
  return 0;
}

int cache_clear(const CommandContext& context) {
  if (!context.options->option_boolean("--force-clear") && !context.options->option_boolean("force")) {
    return report_failure(context, "cache", "cache clear requires --force-clear", std::string(), 3, false, false);
  }
  const std::string root = cache_root(context);
  std::string error;
  gda::cli::platform::fs_remove_tree(root, error);
  JsonValue payload = JsonValue::object();
  payload.set("ok", JsonValue::boolean(true));
  payload.set("root", JsonValue::string(root));
  payload.set("artifacts", JsonValue::number(0));
  payload.set("bytes", JsonValue::number(0));
  write_payload(context, std::move(payload), "cache", true);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
