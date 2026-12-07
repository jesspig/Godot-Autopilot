#include "app/commands/skills.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/skills/asset.hpp"
#include "services/skills/install.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

namespace skills = gda::cli::services::skills;

namespace {

JsonValue string_array(const std::vector<std::string>& values) {
  JsonValue array = JsonValue::array();
  for (const std::string& value : values) array.push(JsonValue::string(value));
  return array;
}

}  // namespace

struct SkillBook {
  std::string name;
  std::string path;
  std::int64_t files = 0;
};

std::string parent(const std::string& path) { return gda::cli::platform::path_parent(path); }

std::string resolve_skills_root(const CommandContext& context) {
  std::string executable;
  if (gda::cli::platform::process_executable_path(executable)) {
    const std::string candidate = gda::cli::platform::path_join(
        parent(parent(parent(executable))), "skills");
    if (gda::cli::platform::fs_is_directory(candidate)) return candidate;
  }
  const std::string project = gda::cli::platform::path_join(
      gda::cli::platform::path_join(context.cwd, ".agents"), "skills");
  if (gda::cli::platform::fs_is_directory(project)) return project;
  return std::string();
}

std::int64_t count_files(const std::string& directory) {
  std::vector<std::string> entries;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(directory, entries, error)) return 0;
  std::int64_t total = 0;
  for (const std::string& entry : entries) {
    const std::string full = gda::cli::platform::path_join(directory, entry);
    if (gda::cli::platform::fs_is_directory(full)) {
      total += count_files(full);
    } else {
      ++total;
    }
  }
  return total;
}

std::vector<SkillBook> list_books(const CommandContext& context) {
  std::vector<SkillBook> books;
  const std::string root = resolve_skills_root(context);
  if (root.empty()) return books;
  std::vector<std::string> entries;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(root, entries, error)) return books;
  for (const std::string& entry : entries) {
    const std::string directory = gda::cli::platform::path_join(root, entry);
    if (!gda::cli::platform::fs_is_directory(directory)) continue;
    if (!gda::cli::platform::fs_exists(gda::cli::platform::path_join(directory, "SKILL.md"))) continue;
    SkillBook book;
    book.name = entry;
    book.path = directory;
    book.files = count_files(directory);
    books.push_back(book);
  }
  std::sort(books.begin(), books.end(), [](const SkillBook& left, const SkillBook& right) {
    return left.name < right.name;
  });
  return books;
}

}  // namespace

int skills_sync(const CommandContext& context) {
  const spec::OptionsView& options = *context.options;
  std::string target_text;
  const std::string target = options.option_text("pathText", target_text) && !target_text.empty()
                                 ? gda::cli::platform::path_absolute(target_text)
                                 : gda::cli::platform::path_join(
                                       gda::cli::platform::path_join(gda::cli::platform::env_home_directory(),
                                                                   ".agents"),
                                       "skills");
  const bool dry_run = options.option_boolean("--check") || options.option_boolean("check");
  const bool force = options.option_boolean("force") || options.option_boolean("--force-install");
  const bool prune = options.option_boolean("--prune") || force;

  skills::Verification verification;
  skills::verify_installed(target, verification);
  if (!dry_run && !force && !verification.ok && verification.reason != "not_installed") {
    return report_failure(context, "skills", "installed skills are damaged: " + verification.reason,
                          "Run 'gda skills sync --force' to repair the managed files.", 2, false, false);
  }

  const std::string root = skills::resolve_skills_root(context.cwd);
  skills::SkillAsset asset;
  std::string error;
  if (!skills::load_skill_asset(root, asset, error)) {
    return report_failure(context, "skills", "the builtin skills archive is unavailable.", std::string(), 2, false,
                          false);
  }
  skills::InstallPlan plan;
  if (!skills::plan_install(target, asset, force, prune, plan, error)) {
    return report_failure(context, "skills", "skills sync failed: " + error, std::string(), 2, false, false);
  }

  skills::InstallResult applied;
  std::vector<std::string> written;
  std::vector<std::string> deleted;
  if (dry_run) {
    for (const skills::SkillFile& file : plan.writes) written.push_back(file.relative);
    written.push_back(".gda-skills-manifest.json");
    deleted = plan.deletes;
  } else if (!skills::apply_install(plan, asset, applied)) {
    return report_failure(context, "skills", "skills sync failed: " + applied.error, std::string(), 2, false, false);
  } else {
    written = applied.written;
    deleted = applied.deleted;
  }

  JsonValue payload = JsonValue::object();
  payload.set("ok", JsonValue::boolean(true));
  payload.set("artifact", JsonValue::string("skills"));
  payload.set("action", JsonValue::string("sync"));
  payload.set("dry_run", JsonValue::boolean(dry_run));
  payload.set("force", JsonValue::boolean(force));
  payload.set("version", JsonValue::string(asset.version));
  payload.set("content_digest", JsonValue::string(asset.content_digest));
  payload.set("target", JsonValue::string(target));
  payload.set("managed_books", string_array(plan.managed_books));
  payload.set("old_version", plan.has_old_version ? JsonValue::string(plan.old_version) : JsonValue::null_value());
  payload.set("would_delete", string_array(plan.deletes));
  payload.set("would_overwrite", string_array(plan.overwrites));
  payload.set("would_remove_retired", string_array(plan.prune ? plan.stale : std::vector<std::string>()));
  payload.set("preserved", string_array(plan.preserved));
  payload.set("written", string_array(written));
  payload.set("deleted", string_array(deleted));
  payload.set("retired_removed", string_array(applied.retired_removed));
  payload.set("rolled_back", JsonValue::boolean(applied.rolled_back));
  JsonValue verification_json = JsonValue::object();
  verification_json.set("ok", JsonValue::boolean(verification.ok));
  verification_json.set("reason", JsonValue::string(verification.reason));
  verification_json.set("version",
                        verification.has_version ? JsonValue::string(verification.version) : JsonValue::null_value());
  payload.set("verification", std::move(verification_json));
  write_payload(context, std::move(payload), "skills", true);
  return 0;
}

int skills_list(const CommandContext& context) {
  const std::vector<SkillBook> books = list_books(context);
  JsonValue payload = JsonValue::array();
  for (const SkillBook& book : books) {
    JsonValue entry = JsonValue::object();
    entry.set("name", JsonValue::string(book.name));
    entry.set("path", JsonValue::string(book.path));
    entry.set("files", JsonValue::number(static_cast<double>(book.files)));
    payload.push(std::move(entry));
  }
  write_payload(context, std::move(payload), "skills", true);
  return 0;
}

int skills_show(const CommandContext& context, const std::vector<std::string>& positional) {
  if (positional.empty()) {
    return report_failure(context, "skills", "skills show requires a skill name", std::string(), 3, false, false);
  }
  const std::string& name = positional[0];
  const std::vector<SkillBook> books = list_books(context);
  const SkillBook* found = nullptr;
  for (const SkillBook& book : books) {
    if (book.name == name) {
      found = &book;
      break;
    }
  }
  if (found == nullptr) {
    return report_failure(context, "skills", "unknown skill: " + name + " (run 'gda skills list')",
                          std::string(), 3, false, false);
  }
  std::string relative;
  if (!context.options->option_text("file", relative) || relative.empty()) relative = "SKILL.md";
  if (relative.find("..") != std::string::npos) {
    return report_failure(context, "skills",
                          "--file must stay inside the skill directory: " + relative, std::string(), 3, false,
                          false);
  }
  const std::string file = gda::cli::platform::path_join(found->path, relative);
  std::string content;
  std::string error;
  if (!gda::cli::platform::fs_read_file(file, content, error)) {
    return report_failure(context, "skills", "skill file not found: " + name + "/" + relative, std::string(), 3,
                          false, false);
  }
  gda::cli::platform::write_stdout(content);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
