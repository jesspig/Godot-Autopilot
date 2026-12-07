#include "app/commands/update.hpp"

#include <string>
#include <vector>

#include <version.hpp>

#include "app/commands/install.hpp"
#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "services/skills/asset.hpp"
#include "services/skills/install.hpp"
#include "services/store/cache.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

namespace skills = gda::cli::services::skills;
namespace store = gda::cli::services::store;

constexpr char kTargetsMessage[] = "update requires cli, skills, plugin, or all";

std::string platform_key() {
  if (gda::cli::platform::path_separator() == '\\') return "windows-x64";
  return "linux-x64";
}

JsonValue update_check_payload(const CommandContext& context) {
  const std::vector<store::CacheManifest> manifests = store::list_cache_manifests(context.plugin_root);
  std::string cached_cli_version;
  std::string cached_cli_source;
  for (const store::CacheManifest& manifest : manifests) {
    if (manifest.artifact != "cli") continue;
    cached_cli_version = manifest.version;
    cached_cli_source = manifest.source;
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
    ok = false;
    results.push(result_item("cli", false, "no cached CLI binary is available for update"));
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
