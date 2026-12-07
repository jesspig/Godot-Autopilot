#pragma once

#include <string>
#include <vector>

#include "services/skills/asset.hpp"

namespace gda {
namespace cli {
namespace services {
namespace skills {

struct InstalledManifest {
  int schema_version = 1;
  std::string version;
  std::string content_digest;
  std::string tree_digest;
  std::vector<std::string> files;
  std::string installed_at;
};

struct InstallPlan {
  std::string target;
  std::vector<SkillFile> writes;
  std::vector<std::string> deletes;
  std::vector<std::string> overwrites;
  std::vector<std::string> stale;
  std::vector<std::string> preserved;
  std::vector<std::string> managed_books;
  bool force = false;
  bool prune = false;
  bool has_old_version = false;
  std::string old_version;
};

struct InstallResult {
  bool ok = false;
  bool rolled_back = false;
  std::vector<std::string> written;
  std::vector<std::string> deleted;
  std::vector<std::string> retired_removed;
  std::string error;
};

struct Verification {
  bool ok = false;
  std::string reason;
  bool has_version = false;
  std::string version;
};

std::string manifest_path(const std::string& target);
bool read_manifest(const std::string& target, InstalledManifest& out, bool& corrupt, std::string& reason);
bool verify_installed(const std::string& target, Verification& out);
bool plan_install(const std::string& target, const SkillAsset& asset, bool force, bool prune, InstallPlan& plan,
                  std::string& error);
bool apply_install(const InstallPlan& plan, const SkillAsset& asset, InstallResult& result);

}  // namespace skills
}  // namespace services
}  // namespace cli
}  // namespace gda
