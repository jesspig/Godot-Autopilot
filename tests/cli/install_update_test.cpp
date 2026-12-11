#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "app/commands/context.hpp"
#include "app/commands/install.hpp"
#include "app/commands/update.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/archive/crc32.hpp"
#include "services/archive/release_asset.hpp"
#include "services/crypto/sha256.hpp"
#include "services/skills/install.hpp"
#include "services/store/cache.hpp"
#include "spec/parse_options.hpp"

namespace {

using gda::cli::app::CommandContext;

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_join(current, ".t");
}

class ScopedEnvironment {
 public:
  explicit ScopedEnvironment(std::string_view name) : name_(name) {
    was_set_ = gda::cli::platform::env_get(name_, value_);
  }

  ~ScopedEnvironment() {
    std::string error;
    if (was_set_) {
      gda::cli::platform::env_set(name_, value_);
    } else {
      gda::cli::platform::env_set(name_, std::string_view());
    }
  }

 private:
  std::string name_;
  std::string value_;
  bool was_set_ = false;
};

void put_u16(std::string& out, std::uint16_t value) {
  out.push_back(static_cast<char>(value & 0xFFu));
  out.push_back(static_cast<char>((value >> 8) & 0xFFu));
}

void put_u32(std::string& out, std::uint32_t value) {
  for (int shift = 0; shift < 32; shift += 8) out.push_back(static_cast<char>((value >> shift) & 0xFFu));
}

std::string build_stored_zip(const std::vector<std::pair<std::string, std::string>>& entries) {
  std::string out;
  struct Record {
    std::uint32_t local = 0;
    std::uint32_t crc = 0;
    std::uint32_t size = 0;
    std::string name;
  };
  std::vector<Record> records;
  for (const auto& entry : entries) {
    Record record;
    record.local = static_cast<std::uint32_t>(out.size());
    record.crc = gda::cli::services::archive::crc32(entry.second);
    record.size = static_cast<std::uint32_t>(entry.second.size());
    record.name = entry.first;
    put_u32(out, 0x04034b50u);
    put_u16(out, 20);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u32(out, record.crc);
    put_u32(out, record.size);
    put_u32(out, record.size);
    put_u16(out, static_cast<std::uint16_t>(entry.first.size()));
    put_u16(out, 0);
    out += entry.first;
    out += entry.second;
    records.push_back(record);
  }
  const std::uint32_t directory_start = static_cast<std::uint32_t>(out.size());
  for (const Record& record : records) {
    put_u32(out, 0x02014b50u);
    put_u16(out, 0x0314);
    put_u16(out, 20);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u32(out, record.crc);
    put_u32(out, record.size);
    put_u32(out, record.size);
    put_u16(out, static_cast<std::uint16_t>(record.name.size()));
    put_u16(out, 0);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u32(out, 0x81A40000u);
    put_u32(out, record.local);
    out += record.name;
  }
  const std::uint32_t directory_size = static_cast<std::uint32_t>(out.size()) - directory_start;
  put_u32(out, 0x06054b50u);
  put_u16(out, 0);
  put_u16(out, 0);
  put_u16(out, static_cast<std::uint16_t>(records.size()));
  put_u16(out, static_cast<std::uint16_t>(records.size()));
  put_u32(out, directory_size);
  put_u32(out, directory_start);
  put_u16(out, 0);
  return out;
}

std::vector<std::string> list_tree(const std::string& root) {
  std::vector<std::string> files;
  std::vector<std::string> entries;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(root, entries, error)) return files;
  for (const std::string& entry : entries) {
    const std::string full = gda::cli::platform::path_join(root, entry);
    if (gda::cli::platform::fs_is_directory(full)) {
      for (const std::string& nested : list_tree(full)) files.push_back(entry + "/" + nested);
      continue;
    }
    files.push_back(entry);
  }
  return files;
}

class InstallUpdateTest : public ::testing::Test {
 protected:
  void SetUp() override {
    github_base_guard_ = std::make_unique<ScopedEnvironment>("GDA_GITHUB_BASE");
    root_ = gda::cli::platform::path_join(
        temp_root(), "gda-install-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
                         std::to_string(gda::cli::platform::clock_now_millis()));
    project_ = gda::cli::platform::path_join(root_, "project");
    std::string error;
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(project_, error)) << error;
  }

  void TearDown() override {
    std::string error;
    gda::cli::platform::fs_remove_tree(root_, error);
    github_base_guard_.reset();
  }

  CommandContext context(std::initializer_list<const char*> argv) {
    std::vector<std::string> args;
    for (const char* item : argv) args.push_back(item);
    gda::cli::spec::ParseFailure failure;
    gda::cli::spec::parse_global_options(args, options_, failure);
    CommandContext context;
    context.options = &options_;
    context.cwd = project_;
    context.plugin_root = gda::cli::platform::path_join(root_, ".godot-autopilot");
    context.cli_home = gda::cli::platform::path_join(context.plugin_root, "cli");
    return context;
  }

  void prepare_cached_plugin_archive() {
    std::string error;
    const std::string cache = gda::cli::platform::path_join(
        gda::cli::platform::path_join(
            gda::cli::platform::path_join(gda::cli::platform::path_join(root_, ".godot-autopilot"), "cache"),
            "plugin"),
        "0.3.8-dev");
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(cache, error)) << error;
    const std::string zip = build_stored_zip(
        {{"addons/godot-autopilot/godot-autopilot.gdextension", "[configuration]"},
         {"addons/godot-autopilot/bin/libgda.so", "binary"}});
    const std::string asset = gda::cli::platform::path_join(cache, "addons.zip");
    ASSERT_TRUE(gda::cli::platform::fs_write_file(asset, zip, error)) << error;
    gda::cli::services::store::CacheManifest manifest;
    manifest.artifact = "plugin";
    manifest.version = "0.3.8-dev";
    manifest.source = "cache";
    manifest.asset = "addons.zip";
    manifest.sha256 = gda::cli::services::crypto::sha256_hex(zip);
    manifest.size = static_cast<double>(zip.size());
    manifest.fetched_at = "2026-12-08T00:00:00.000Z";
    ASSERT_TRUE(gda::cli::services::store::write_cache_manifest(
        gda::cli::platform::path_join(root_, ".godot-autopilot"), manifest, error))
        << error;
  }


  void prepare_cached_skills_archive() {
    std::string error;
    const std::string cache = gda::cli::platform::path_join(
        gda::cli::platform::path_join(
            gda::cli::platform::path_join(gda::cli::platform::path_join(root_, ".godot-autopilot"), "cache"),
            "skills"),
        "9.9.9");
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(cache, error)) << error;
    const std::string zip = build_stored_zip(
        {{"skills/demo/SKILL.md", "# Demo\n"}, {"skills/demo/references/a.md", "# A\n"},
         {"manifest.json", "{}"}});
    const std::string asset = gda::cli::platform::path_join(cache, "skills.zip");
    ASSERT_TRUE(gda::cli::platform::fs_write_file(asset, zip, error)) << error;
    gda::cli::services::store::CacheManifest manifest;
    manifest.artifact = "skills";
    manifest.version = "9.9.9";
    manifest.source = "github";
    manifest.asset = "skills.zip";
    manifest.sha256 = gda::cli::services::crypto::sha256_hex(zip);
    manifest.size = static_cast<double>(zip.size());
    manifest.fetched_at = "2026-12-08T00:00:00.000Z";
    ASSERT_TRUE(gda::cli::services::store::write_cache_manifest(
        gda::cli::platform::path_join(root_, ".godot-autopilot"), manifest, error))
        << error;
  }

  std::string root_;
  std::string project_;
  gda::cli::spec::OptionsView options_;
  std::unique_ptr<ScopedEnvironment> github_base_guard_;
};


TEST_F(InstallUpdateTest, InstallSkillsFromCacheInstallsTheCachedArchive) {
  prepare_cached_skills_archive();
  const std::string target = gda::cli::platform::path_join(project_, "skills-target");
  const std::string source_flag = "--source=cache";
  const std::string path_flag = "--path=" + target;
  CommandContext ctx = context({source_flag.c_str(), path_flag.c_str()});
  EXPECT_EQ(gda::cli::app::install_skills(ctx), 0);
  EXPECT_TRUE(gda::cli::platform::fs_exists(
      gda::cli::platform::path_join(gda::cli::platform::path_join(target, "demo"), "SKILL.md")));
  gda::cli::services::skills::InstalledManifest manifest;
  bool corrupt = false;
  std::string reason;
  ASSERT_TRUE(gda::cli::services::skills::read_manifest(target, manifest, corrupt, reason)) << reason;
  EXPECT_EQ(manifest.version, "9.9.9");
}

TEST_F(InstallUpdateTest, InstallSkillsOfflinePrefersTheCachedArchive) {
  prepare_cached_skills_archive();
  const std::string target = gda::cli::platform::path_join(project_, "skills-offline");
  const std::string path_flag = "--path=" + target;
  CommandContext ctx = context({"--offline", path_flag.c_str()});
  EXPECT_EQ(gda::cli::app::install_skills(ctx), 0);
  gda::cli::services::skills::InstalledManifest manifest;
  bool corrupt = false;
  std::string reason;
  ASSERT_TRUE(gda::cli::services::skills::read_manifest(target, manifest, corrupt, reason)) << reason;
  EXPECT_EQ(manifest.version, "9.9.9");
}


TEST_F(InstallUpdateTest, ReleaseAssetReportsEveryTagFailure) {
  ASSERT_TRUE(gda::cli::platform::env_set("GDA_GITHUB_BASE", "http://127.0.0.1:1/releases"));
  gda::cli::services::archive::ReleaseAsset asset;
  std::string error;
  EXPECT_FALSE(gda::cli::services::archive::download_release_asset("skills.zip", "0.3.8-dev", project_, asset, error));
  EXPECT_NE(error.find("GDA_GITHUB_BASE must use https and point to github.com"), std::string::npos);
  EXPECT_TRUE(asset.path.empty());
  gda::cli::platform::env_set("GDA_GITHUB_BASE", "");
}

TEST_F(InstallUpdateTest, ReleaseAssetRejectsRedirectedBaseUrls) {
  const char* rejected[] = {
      "https://evil.example/releases",
      "http://github.com/releases",
      "https://github.com.evil.example/releases",
      "https://github.com:8443/releases",
      "github.com/releases",
  };
  for (const char* base : rejected) {
    ASSERT_TRUE(gda::cli::platform::env_set("GDA_GITHUB_BASE", base));
    gda::cli::services::archive::ReleaseAsset asset;
    std::string error;
    EXPECT_FALSE(gda::cli::services::archive::download_release_asset(
        "skills.zip", "0.3.8-dev", project_, asset, error)) << base;
    EXPECT_NE(error.find("GDA_GITHUB_BASE"), std::string::npos) << base;
  }
  gda::cli::platform::env_set("GDA_GITHUB_BASE", "");
}

}  // namespace

TEST_F(InstallUpdateTest, UpdateRejectsUnknownTargets) {
  CommandContext ctx = context({"bogus"});
  EXPECT_EQ(gda::cli::app::update_run(ctx), 3);
}

TEST_F(InstallUpdateTest, UpdateCheckDoesNotWrite) {
  std::string error;
  ASSERT_TRUE(gda::cli::platform::fs_make_directories(
      gda::cli::platform::path_join(root_, ".godot-autopilot"), error))
      << error;
  const std::vector<std::string> before = list_tree(root_);
  CommandContext ctx = context({"cli", "--check"});
  EXPECT_EQ(gda::cli::app::update_run(ctx), 0);
  EXPECT_EQ(list_tree(root_), before);
}

TEST_F(InstallUpdateTest, InstallPluginRequiresTheCacheDirectory) {
  CommandContext ctx = context({});
  EXPECT_EQ(gda::cli::app::install_plugin(ctx), 1);
  EXPECT_FALSE(gda::cli::platform::fs_exists(
      gda::cli::platform::path_join(project_, "addons/godot-autopilot")));
}

TEST_F(InstallUpdateTest, InstallPluginUnpacksTheCachedArchive) {
  prepare_cached_plugin_archive();
  CommandContext ctx = context({});
  ASSERT_EQ(gda::cli::app::install_plugin(ctx), 0);
  const std::string target = gda::cli::platform::path_join(
      gda::cli::platform::path_join(project_, "addons"), "godot-autopilot");
  EXPECT_TRUE(gda::cli::platform::fs_exists(
      gda::cli::platform::path_join(target, "godot-autopilot.gdextension")));
  EXPECT_TRUE(gda::cli::platform::fs_exists(
      gda::cli::platform::path_join(gda::cli::platform::path_join(target, "bin"), "libgda.so")));
}
