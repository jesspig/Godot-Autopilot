#include "services/skills/install.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"

namespace gda {
namespace cli {
namespace services {
namespace skills {
namespace {

using gda::cli::model::JsonValue;

constexpr char kManifestName[] = ".gda-skills-manifest.json";

std::string iso_now() { return gda::cli::platform::clock_format_iso_millis(gda::cli::platform::clock_now_millis()); }

std::string book_of(const std::string& relative) {
  const std::size_t slash = relative.find('/');
  return slash == std::string::npos ? relative : relative.substr(0, slash);
}

bool has_suffix(const std::string& text, const char* suffix) {
  const std::size_t length = std::char_traits<char>::length(suffix);
  return text.size() >= length && text.compare(text.size() - length, length, suffix) == 0;
}

void walk_markdown(const std::string& directory, const std::string& prefix, std::vector<std::string>& out,
                   std::string& error) {
  std::vector<std::string> entries;
  if (!gda::cli::platform::fs_list_directory(directory, entries, error)) return;
  for (const std::string& entry : entries) {
    const std::string full = gda::cli::platform::path_join(directory, entry);
    const std::string relative = prefix.empty() ? entry : prefix + "/" + entry;
    if (gda::cli::platform::fs_is_directory(full)) {
      walk_markdown(full, relative, out, error);
      continue;
    }
    if (has_suffix(entry, ".md")) out.push_back(relative);
  }
}

bool write_file_atomic(const std::string& path, const std::string& content, std::string& error) {
  const std::string directory = gda::cli::platform::path_parent(path);
  if (!gda::cli::platform::fs_make_directories(directory, error)) return false;
  const std::string temp = path + "." + std::to_string(gda::cli::platform::process_current_pid()) + ".tmp";
  if (!gda::cli::platform::fs_write_file(temp, content, error)) return false;
  return gda::cli::platform::fs_replace_file(temp, path, error);
}

std::string manifest_text(const InstalledManifest& manifest) {
  JsonValue value = JsonValue::object();
  value.set("schema_version", JsonValue::number(manifest.schema_version));
  value.set("version", JsonValue::string(manifest.version));
  value.set("content_digest", JsonValue::string(manifest.content_digest));
  value.set("tree_digest", JsonValue::string(manifest.tree_digest));
  JsonValue files = JsonValue::array();
  for (const std::string& file : manifest.files) files.push(JsonValue::string(file));
  value.set("files", std::move(files));
  value.set("installed_at", JsonValue::string(manifest.installed_at));
  return value.dump_pretty() + "\n";
}

}  // namespace

std::string manifest_path(const std::string& target) {
  return gda::cli::platform::path_join(target, kManifestName);
}

bool read_manifest(const std::string& target, InstalledManifest& out, bool& corrupt, std::string& reason) {
  corrupt = false;
  reason.clear();
  const std::string file = manifest_path(target);
  if (!gda::cli::platform::fs_exists(file)) {
    reason = "not_installed";
    return false;
  }
  std::string text;
  std::string error;
  if (!gda::cli::platform::fs_read_file(file, text, error)) {
    corrupt = true;
    reason = "unreadable";
    return false;
  }
  JsonValue document;
  std::string parse_error;
  if (!gda::cli::model::parse_json(text, document, parse_error) || !document.is_object()) {
    corrupt = true;
    reason = "manifest is not valid JSON";
    return false;
  }
  const JsonValue* schema = document.find("schema_version");
  const JsonValue* version = document.find("version");
  const JsonValue* content_digest = document.find("content_digest");
  const JsonValue* tree_digest = document.find("tree_digest");
  const JsonValue* files = document.find("files");
  if (schema == nullptr || !schema->is_number() || static_cast<int>(schema->as_number()) != 1 ||
      version == nullptr || !version->is_string() || content_digest == nullptr || !content_digest->is_string() ||
      tree_digest == nullptr || !tree_digest->is_string() || files == nullptr || !files->is_array()) {
    corrupt = true;
    reason = "manifest schema is invalid";
    return false;
  }
  out = InstalledManifest();
  out.schema_version = 1;
  out.version = version->as_string();
  out.content_digest = content_digest->as_string();
  out.tree_digest = tree_digest->as_string();
  const JsonValue* installed = document.find("installed_at");
  out.installed_at = installed != nullptr && installed->is_string() ? installed->as_string() : std::string();
  for (const JsonValue& item : files->items()) {
    if (item.is_string()) out.files.push_back(item.as_string());
  }
  return true;
}

bool verify_installed(const std::string& target, Verification& out) {
  out = Verification();
  InstalledManifest manifest;
  bool corrupt = false;
  std::string reason;
  if (!read_manifest(target, manifest, corrupt, reason)) {
    out.ok = false;
    out.reason = corrupt ? reason : "not_installed";
    return false;
  }
  out.has_version = true;
  out.version = manifest.version;
  std::vector<SkillFile> files;
  for (const std::string& relative : manifest.files) {
    if (relative.find("..") != std::string::npos) {
      out.reason = "installed manifest declares an out-of-scope path: " + relative;
      return false;
    }
    std::string content;
    std::string error;
    if (!gda::cli::platform::fs_read_file(gda::cli::platform::path_join(target, relative), content, error)) {
      out.reason = "missing managed file: " + relative;
      return false;
    }
    SkillFile file;
    file.relative = relative;
    file.content = content;
    files.push_back(file);
  }
  if (skill_tree_digest(files) != manifest.tree_digest) {
    out.reason = "installed skills content digest mismatch";
    return false;
  }
  out.ok = true;
  out.reason = "ok";
  return true;
}

bool plan_install(const std::string& target, const SkillAsset& asset, bool force, bool prune, InstallPlan& plan,
                  std::string& error) {
  error.clear();
  plan = InstallPlan();
  plan.target = target;
  plan.force = force;
  plan.prune = prune;
  plan.writes = asset.files;

  std::vector<std::string> books;
  for (const SkillFile& file : plan.writes) {
    const std::string book = book_of(file.relative);
    if (book.empty() || book == file.relative) {
      error = "skill asset declares an out-of-scope path: " + file.relative;
      return false;
    }
    if (std::find(books.begin(), books.end(), book) == books.end()) books.push_back(book);
  }
  plan.managed_books = books;

  InstalledManifest manifest;
  bool corrupt = false;
  std::string reason;
  const bool has_manifest = read_manifest(target, manifest, corrupt, reason);
  if (corrupt && !force) {
    error = "installed skills manifest is corrupt: " + reason;
    return false;
  }
  if (has_manifest) {
    plan.has_old_version = true;
    plan.old_version = manifest.version;
    for (const std::string& relative : manifest.files) {
      const bool desired = std::any_of(plan.writes.begin(), plan.writes.end(),
                                       [&relative](const SkillFile& file) { return file.relative == relative; });
      if (!desired) plan.deletes.push_back(relative);
    }
  }
  for (const std::string& book : books) {
    std::vector<std::string> found;
    std::string walk_error;
    walk_markdown(gda::cli::platform::path_join(target, book), book, found, walk_error);
    for (const std::string& relative : found) {
      const bool desired = std::any_of(plan.writes.begin(), plan.writes.end(),
                                       [&relative](const SkillFile& file) { return file.relative == relative; });
      if (desired) continue;
      if (std::find(plan.deletes.begin(), plan.deletes.end(), relative) == plan.deletes.end()) {
        plan.deletes.push_back(relative);
      }
    }
  }
  for (const std::string& book : retired_skills()) {
    if (gda::cli::platform::fs_is_directory(gda::cli::platform::path_join(target, book))) {
      plan.stale.push_back(book);
    }
  }
  for (const SkillFile& file : plan.writes) {
    const std::string path = gda::cli::platform::path_join(target, file.relative);
    std::string existing;
    std::string read_error;
    if (!gda::cli::platform::fs_read_file(path, existing, read_error)) continue;
    if (existing != file.content) plan.overwrites.push_back(file.relative);
  }
  return true;
}

bool apply_install(const InstallPlan& plan, const SkillAsset& asset, InstallResult& result) {
  result = InstallResult();
  std::string error;
  if (!gda::cli::platform::fs_make_directories(plan.target, error)) {
    result.error = error;
    return false;
  }
  for (const SkillFile& file : plan.writes) {
    if (!write_file_atomic(gda::cli::platform::path_join(plan.target, file.relative), file.content, error)) {
      result.error = error;
      return false;
    }
    result.written.push_back(file.relative);
  }
  for (const std::string& relative : plan.deletes) {
    std::string remove_error;
    if (gda::cli::platform::fs_remove_file(gda::cli::platform::path_join(plan.target, relative), remove_error)) {
      result.deleted.push_back(relative);
    }
  }
  if (plan.prune) {
    for (const std::string& book : plan.stale) {
      std::string remove_error;
      if (gda::cli::platform::fs_remove_tree(gda::cli::platform::path_join(plan.target, book), remove_error)) {
        result.retired_removed.push_back(book);
      }
    }
  }
  InstalledManifest manifest;
  manifest.version = asset.version;
  manifest.content_digest = asset.content_digest;
  manifest.tree_digest = asset.tree_digest;
  for (const SkillFile& file : plan.writes) manifest.files.push_back(file.relative);
  std::sort(manifest.files.begin(), manifest.files.end());
  manifest.installed_at = iso_now();
  if (!write_file_atomic(manifest_path(plan.target), manifest_text(manifest), error)) {
    result.error = error;
    return false;
  }
  result.written.push_back(kManifestName);

  Verification verification;
  if (!verify_installed(plan.target, verification)) {
    result.error = verification.reason;
    return false;
  }
  result.ok = true;
  return true;
}

}  // namespace skills
}  // namespace services
}  // namespace cli
}  // namespace gda
