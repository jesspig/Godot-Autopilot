#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace gda {
namespace cli {
namespace services {
namespace skills {

struct SkillFile {
  std::string relative;
  std::string content;
};

struct SkillAsset {
  std::string version;
  std::string content_digest;
  std::string tree_digest;
  std::vector<SkillFile> files;
};

std::string resolve_skills_root(const std::string& cwd);
std::vector<std::string> retired_skills();
bool collect_skill_files(const std::string& root, std::vector<SkillFile>& out, std::string& error);
bool collect_tree_files(const std::string& root, std::vector<SkillFile>& out, std::string& error);
bool load_skill_asset(const std::string& root, SkillAsset& out, std::string& error);
std::string skill_tree_digest(const std::vector<SkillFile>& files);
std::string skill_content_digest(std::string_view version, const std::string& tree_digest);
std::string skills_version(const std::string& root);

}  // namespace skills
}  // namespace services
}  // namespace cli
}  // namespace gda
