#include "app/commands/install.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "services/skills/asset.hpp"
#include "services/skills/install.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

namespace skills = gda::cli::services::skills;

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
  if (source == "online") {
    return report_failure(context, "install.skills", "downloading the skills archive is not available in this build yet.",
                          "Use --source builtin or --source auto.", 2, false, false);
  }
  if (source == "cache") {
    return report_failure(context, "install.skills", "no cached skills archive is available.", std::string(), 2,
                          false, false);
  }

  const std::string root = skills::resolve_skills_root(context.cwd);
  skills::SkillAsset asset;
  if (!skills::load_skill_asset(root, asset, error)) {
    return report_failure(context, "install.skills", "the builtin skills archive is unavailable.",
                          "Use --source online or --source cache.", 2, false, false);
  }

  std::string target_text;
  const std::string target = options.option_text("pathText", target_text) && !target_text.empty()
                                 ? gda::cli::platform::path_absolute(target_text)
                                 : default_target();
  const bool force = options.option_boolean("force") || options.option_boolean("--force-install");
  const bool prune = options.option_boolean("--prune");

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
  payload.set("version", JsonValue::string(asset.version));
  payload.set("asset_version", JsonValue::string(asset.version));
  payload.set("content_digest", JsonValue::string(asset.content_digest));
  payload.set("tree_digest", JsonValue::string(asset.tree_digest));
  payload.set("origin", JsonValue::string("builtin"));
  payload.set("target", JsonValue::string(target));
  payload.set("files", JsonValue::number(static_cast<double>(asset.files.size())));
  payload.set("skills", string_array(plan.managed_books));
  payload.set("stale", string_array(plan.stale));
  payload.set("removed", string_array(applied.retired_removed));
  payload.set("preserved", string_array(plan.preserved));
  payload.set("cache_version", JsonValue::null_value());
  payload.set("cache_version_matches_asset", JsonValue::null_value());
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
