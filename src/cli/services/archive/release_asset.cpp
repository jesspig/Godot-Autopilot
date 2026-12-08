#include "services/archive/release_asset.hpp"

#include <string>
#include <utility>
#include <vector>

#include "platform/platform.hpp"
#include "services/archive/download.hpp"

namespace gda {
namespace cli {
namespace services {
namespace archive {
namespace {

constexpr char kDefaultGithubBase[] = "https://github.com/jesspig/Godot-Autopilot/releases";
constexpr char kSumsFile[] = "sha256sums.txt";
constexpr int kConnectTimeoutSeconds = 3;
constexpr int kMaxTimeSeconds = 15;

std::string github_base() {
  std::string override_base;
  if (gda::cli::platform::env_get_non_empty("GDA_GITHUB_BASE", override_base)) return override_base;
  return kDefaultGithubBase;
}

std::string trim_slashes(std::string text) {
  while (!text.empty() && text.back() == '/') text.pop_back();
  return text;
}

std::vector<std::string> asset_tags(std::string_view version) {
  std::string normalized(version);
  if (!normalized.empty() && normalized[0] == 'v') normalized = normalized.substr(1);
  std::vector<std::string> tags;
  if (normalized.empty()) return tags;
  tags.push_back("v" + normalized);
  if (normalized != tags.front()) tags.push_back(normalized);
  return tags;
}

std::string asset_url(const std::string& base, const std::string& tag, std::string_view asset) {
  return trim_slashes(base) + "/download/" + tag + "/" + std::string(asset);
}

}  // namespace

bool download_release_asset(std::string_view asset, std::string_view version, const std::string& dest_dir,
                            ReleaseAsset& out, std::string& error) {
  out = ReleaseAsset();
  error.clear();
  const std::vector<std::string> tags = asset_tags(version);
  if (tags.empty()) {
    error = "a release version is required to download an asset";
    return false;
  }
  if (!gda::cli::platform::fs_make_directories(dest_dir, error)) return false;
  const std::string base = github_base();
  std::string failures;
  for (const std::string& tag : tags) {
    const std::string target =
        gda::cli::platform::path_join(dest_dir, std::string(asset));
    std::string remove_error;
    gda::cli::platform::fs_remove_file(target, remove_error);
    const DownloadResult downloaded = download_url(asset_url(base, tag, asset), target,
                                                   kConnectTimeoutSeconds, kMaxTimeSeconds);
    if (!downloaded.ok) {
      failures += (failures.empty() ? "" : "; ") + tag + ": " + downloaded.error;
      gda::cli::platform::fs_remove_file(target, remove_error);
      continue;
    }
    const std::string sums_path = gda::cli::platform::path_join(dest_dir, kSumsFile);
    const DownloadResult sums = download_url(asset_url(base, tag, kSumsFile), sums_path,
                                             kConnectTimeoutSeconds, kMaxTimeSeconds);
    std::string sums_text;
    if (!sums.ok || !gda::cli::platform::fs_read_file(sums_path, sums_text, remove_error)) {
      failures += (failures.empty() ? "" : "; ") + tag + ": " + (sums.ok ? remove_error : sums.error);
      gda::cli::platform::fs_remove_file(target, remove_error);
      continue;
    }
    std::string expected;
    if (!parse_sha256sums(sums_text, asset, expected)) {
      failures += (failures.empty() ? "" : "; ") + tag + ": " + std::string(asset) + " is not listed in " +
                  kSumsFile;
      gda::cli::platform::fs_remove_file(target, remove_error);
      continue;
    }
    std::string verify_error;
    if (!verify_file_sha256(target, expected, verify_error)) {
      failures += (failures.empty() ? "" : "; ") + tag + ": " + verify_error;
      gda::cli::platform::fs_remove_file(target, remove_error);
      continue;
    }
    out.path = target;
    out.source = "github";
    return true;
  }
  error = "no source could provide " + std::string(asset) + " v" + std::string(version) + ": " + failures;
  return false;
}

}  // namespace archive
}  // namespace services
}  // namespace cli
}  // namespace gda
