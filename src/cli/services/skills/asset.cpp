#include "services/skills/asset.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include <version.hpp>

#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/crypto/sha256.hpp"

namespace gda {
namespace cli {
namespace services {
namespace skills {
namespace {

constexpr int kSchemaVersion = 1;

std::string normalize_newlines(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (std::size_t index = 0; index < text.size(); ++index) {
    if (text[index] == '\r' && index + 1 < text.size() && text[index + 1] == '\n') continue;
    out.push_back(text[index]);
  }
  return out;
}

std::size_t utf16_length(std::string_view text) {
  std::size_t units = 0;
  std::size_t index = 0;
  while (index < text.size()) {
    const unsigned char lead = static_cast<unsigned char>(text[index]);
    if ((lead & 0x80u) == 0) {
      index += 1;
    } else if ((lead & 0xE0u) == 0xC0u) {
      index += 2;
    } else if ((lead & 0xF0u) == 0xE0u) {
      index += 3;
    } else {
      index += 4;
      units += 2;
      continue;
    }
    ++units;
  }
  return units;
}

std::string ascii_lower(std::string_view text) {
  std::string out(text);
  for (char& ch : out) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return out;
}

bool locale_less(const std::string& left, const std::string& right) {
  const std::string low_left = ascii_lower(left);
  const std::string low_right = ascii_lower(right);
  if (low_left != low_right) return low_left < low_right;
  return left < right;
}

void walk(const std::string& directory, const std::string& prefix, std::vector<SkillFile>& out,
          std::string& error) {
  std::vector<std::string> entries;
  if (!gda::cli::platform::fs_list_directory(directory, entries, error)) return;
  std::sort(entries.begin(), entries.end(), locale_less);
  for (const std::string& entry : entries) {
    const std::string full = gda::cli::platform::path_join(directory, entry);
    const std::string relative = prefix.empty() ? entry : prefix + "/" + entry;
    if (gda::cli::platform::fs_is_directory(full)) {
      walk(full, relative, out, error);
      continue;
    }
    if (entry.size() < 3 || entry.compare(entry.size() - 3, 3, ".md") != 0) {
      error = relative + ": only markdown files are allowed";
      return;
    }
    std::string content;
    if (!gda::cli::platform::fs_read_file(full, content, error)) return;
    SkillFile file;
    file.relative = relative;
    file.content = normalize_newlines(content);
    out.push_back(file);
  }
}

}  // namespace

std::string resolve_skills_root(const std::string& cwd) {
  std::string executable;
  if (gda::cli::platform::process_executable_path(executable)) {
    std::string directory = gda::cli::platform::path_parent(executable);
    for (int level = 0; level < 3; ++level) {
      const std::string candidate = gda::cli::platform::path_join(directory, "skills");
      if (gda::cli::platform::fs_is_directory(candidate)) return candidate;
      directory = gda::cli::platform::path_parent(directory);
    }
  }
  const std::string project = gda::cli::platform::path_join(
      gda::cli::platform::path_join(cwd, ".agents"), "skills");
  if (gda::cli::platform::fs_is_directory(project)) return project;
  return std::string();
}

std::vector<std::string> retired_skills() {
  return {"godot-autopilot-content", "godot-autopilot-csharp", "godot-autopilot-resources",
          "godot-autopilot-runtime", "godot-autopilot-scene-system", "godot-autopilot-scripting",
          "godot-autopilot-servers", "godot-autopilot-setup", "godot-autopilot-tools"};
}

bool collect_skill_files(const std::string& root, std::vector<SkillFile>& out, std::string& error) {
  out.clear();
  error.clear();
  if (root.empty() || !gda::cli::platform::fs_is_directory(root)) {
    error = "skills root does not exist";
    return false;
  }
  walk(root, std::string(), out, error);
  if (!error.empty()) return false;
  return true;
}

bool collect_tree_files(const std::string& root, std::vector<SkillFile>& out, std::string& error) {
  out.clear();
  error.clear();
  if (root.empty() || !gda::cli::platform::fs_is_directory(root)) {
    error = "archive root does not exist";
    return false;
  }
  std::vector<std::string> pending = {root};
  while (!pending.empty()) {
    const std::string directory = pending.back();
    pending.pop_back();
    std::vector<std::string> entries;
    if (!gda::cli::platform::fs_list_directory(directory, entries, error)) return false;
    std::sort(entries.begin(), entries.end(), locale_less);
    for (const std::string& entry : entries) {
      const std::string full = gda::cli::platform::path_join(directory, entry);
      if (gda::cli::platform::fs_is_directory(full)) {
        pending.push_back(full);
        continue;
      }
      std::string relative = full.substr(root.size());
      while (!relative.empty() && (relative.front() == '/' || relative.front() == '\\')) relative.erase(0, 1);
      std::string content;
      if (!gda::cli::platform::fs_read_file(full, content, error)) return false;
      SkillFile file;
      file.relative = relative;
      file.content = normalize_newlines(content);
      out.push_back(std::move(file));
    }
  }
  std::sort(out.begin(), out.end(), [](const SkillFile& left, const SkillFile& right) {
    return left.relative < right.relative;
  });
  return true;
}

std::string skills_version(const std::string& root) {
  const std::string version_file =
      gda::cli::platform::path_join(gda::cli::platform::path_parent(root), "VERSION");
  std::string text;
  std::string error;
  if (gda::cli::platform::fs_read_file(version_file, text, error)) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
      text.pop_back();
    }
    if (!text.empty()) return text;
  }
  return GDA_VERSION;
}

std::string skill_tree_digest(const std::vector<SkillFile>& files) {
  std::vector<const SkillFile*> sorted;
  for (const SkillFile& file : files) sorted.push_back(&file);
  std::sort(sorted.begin(), sorted.end(), [](const SkillFile* left, const SkillFile* right) {
    return left->relative < right->relative;
  });
  std::string payload = std::to_string(kSchemaVersion) + "\n" + std::to_string(sorted.size());
  for (const SkillFile* file : sorted) {
    payload += "\n" + file->relative + "\t" + std::to_string(utf16_length(file->content));
    payload += "\n" + file->content;
  }
  return gda::cli::services::crypto::sha256_hex(payload);
}

std::string skill_content_digest(std::string_view version, const std::string& tree_digest) {
  std::string payload = std::to_string(kSchemaVersion);
  payload += "\n";
  payload += std::string(version);
  payload += "\n";
  payload += tree_digest;
  return gda::cli::services::crypto::sha256_hex(payload);
}

bool load_skill_asset(const std::string& root, SkillAsset& out, std::string& error) {
  out = SkillAsset();
  if (!collect_skill_files(root, out.files, error)) return false;
  out.version = skills_version(root);
  out.tree_digest = skill_tree_digest(out.files);
  out.content_digest = skill_content_digest(out.version, out.tree_digest);
  return true;
}

}  // namespace skills
}  // namespace services
}  // namespace cli
}  // namespace gda
