#include "app/commands/skills.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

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
