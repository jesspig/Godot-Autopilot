#include "app/commands/cache.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "app/output.hpp"
#include "model/json_value.hpp"
#include "services/store/cache.hpp"

namespace gda {
namespace cli {
namespace app {

namespace store = gda::cli::services::store;

namespace {

using gda::cli::model::JsonValue;

constexpr char kArtifactsMessage[] = "--artifact must be one of cli, plugin, skills";

JsonValue manifest_json(const store::CacheManifest& manifest) {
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

bool valid_artifact(const std::string& artifact) {
  return artifact == "cli" || artifact == "plugin" || artifact == "skills";
}

}  // namespace

int cache_list(const CommandContext& context) {
  const spec::OptionsView& options = *context.options;
  std::string artifact;
  const bool has_artifact = options.option_text("artifactText", artifact);
  if (has_artifact && !valid_artifact(artifact)) {
    return report_failure(context, "cache", kArtifactsMessage, std::string(), 3, false, false);
  }
  const std::vector<store::CacheManifest> manifests = store::list_cache_manifests(context.plugin_root);
  JsonValue payload = JsonValue::object();
  payload.set("root", JsonValue::string(store::cache_root(context.plugin_root)));
  JsonValue array = JsonValue::array();
  for (const store::CacheManifest& manifest : manifests) {
    if (has_artifact && manifest.artifact != artifact) continue;
    array.push(manifest_json(manifest));
  }
  payload.set("manifests", std::move(array));
  write_payload(context, std::move(payload), "cache", true);
  return 0;
}

int cache_info(const CommandContext& context) {
  const std::vector<store::CacheManifest> manifests = store::list_cache_manifests(context.plugin_root);
  JsonValue by_artifact = JsonValue::object();
  double bytes = 0.0;
  int builtin = 0;
  for (const store::CacheManifest& manifest : manifests) {
    double count = 0.0;
    const JsonValue* existing = by_artifact.find(manifest.artifact);
    if (existing != nullptr) count = existing->as_number();
    by_artifact.set(manifest.artifact, JsonValue::number(count + 1));
    bytes += manifest.size;
    if (manifest.builtin) ++builtin;
  }
  JsonValue payload = JsonValue::object();
  payload.set("root", JsonValue::string(store::cache_root(context.plugin_root)));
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
  const store::CacheCleanResult result = store::clean_cache(context.plugin_root);
  JsonValue payload = JsonValue::object();
  payload.set("ok", JsonValue::boolean(true));
  payload.set("root", JsonValue::string(store::cache_root(context.plugin_root)));
  payload.set("artifacts", JsonValue::number(result.removed));
  payload.set("bytes", JsonValue::number(result.bytes));
  write_payload(context, std::move(payload), "cache", true);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
