#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/skills/asset.hpp"
#include "services/skills/install.hpp"

namespace {

using namespace gda::cli::services::skills;

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_join(current, "gda_test_tmp");
}

std::string repo_skills_root() {
  std::string directory = gda::cli::platform::path_absolute(".");
  for (int level = 0; level < 5; ++level) {
    const std::string candidate = gda::cli::platform::path_join(directory, "skills");
    if (gda::cli::platform::fs_exists(
            gda::cli::platform::path_join(gda::cli::platform::path_join(candidate, "godot-autopilot"), "SKILL.md"))) {
      return candidate;
    }
    directory = gda::cli::platform::path_parent(directory);
  }
  return std::string();
}

class SkillsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = gda::cli::platform::path_join(
        temp_root(), "gda-skills-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
                         std::to_string(gda::cli::platform::clock_now_millis()));
    std::string error;
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(root_, error)) << error;
  }

  void TearDown() override {
    std::string error;
    gda::cli::platform::fs_remove_tree(root_, error);
  }

  std::string root_;
};

}  // namespace

TEST(SkillsAsset, MatchesTheEmbeddedAssetDigests) {
  const std::string skills_root = repo_skills_root();
  ASSERT_FALSE(skills_root.empty()) << "repo skills directory not found";
  SkillAsset asset;
  std::string error;
  ASSERT_TRUE(load_skill_asset(skills_root, asset, error)) << error;
  EXPECT_EQ(asset.files.size(), 24u);
  EXPECT_FALSE(asset.version.empty());

  const std::string repo_root = gda::cli::platform::path_parent(skills_root);
  const std::string golden_file = gda::cli::platform::path_join(
      gda::cli::platform::path_join(gda::cli::platform::path_join(repo_root, "tests"), "data/cli_golden"),
      "golden.jsonl");
  std::string text;
  ASSERT_TRUE(gda::cli::platform::fs_read_file(golden_file, text, error)) << error;
  gda::cli::model::JsonValue document;
  std::string parse_error;
  bool found = false;
  std::size_t start = 0;
  while (start <= text.size() && !found) {
    const std::size_t end = text.find('\n', start);
    const std::string line = end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    if (line.find("\"cmd.install.skills.base\"") != std::string::npos) {
      found = gda::cli::model::parse_json(line, document, parse_error);
      break;
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
  ASSERT_TRUE(found) << "cmd.install.skills.base golden not found";
  const gda::cli::model::JsonValue* stdout_field = document.find("stdout");
  ASSERT_NE(stdout_field, nullptr);
  gda::cli::model::JsonValue envelope;
  std::string envelope_error;
  ASSERT_TRUE(gda::cli::model::parse_json(stdout_field->as_string(), envelope, envelope_error)) << envelope_error;
  const gda::cli::model::JsonValue* payload = envelope.find("data");
  ASSERT_NE(payload, nullptr);
  const gda::cli::model::JsonValue* digest = payload->find("content_digest");
  const gda::cli::model::JsonValue* tree = payload->find("tree_digest");
  ASSERT_NE(digest, nullptr);
  ASSERT_NE(tree, nullptr);
  EXPECT_EQ(asset.content_digest, digest->as_string());
  EXPECT_EQ(asset.tree_digest, tree->as_string());
}

TEST_F(SkillsTest, InstallsFilesAndManifestThenVerifies) {
  const std::string skills_root = repo_skills_root();
  ASSERT_FALSE(skills_root.empty());
  SkillAsset asset;
  std::string error;
  ASSERT_TRUE(load_skill_asset(skills_root, asset, error)) << error;
  const std::string target = gda::cli::platform::path_join(root_, "installed");
  InstallPlan plan;
  ASSERT_TRUE(plan_install(target, asset, false, false, plan, error)) << error;
  InstallResult applied;
  ASSERT_TRUE(apply_install(plan, asset, applied)) << applied.error;
  EXPECT_EQ(applied.written.size(), asset.files.size() + 1);
  EXPECT_EQ(applied.written.back(), ".gda-skills-manifest.json");
  Verification verification;
  ASSERT_TRUE(verify_installed(target, verification));
  EXPECT_TRUE(verification.ok);
  EXPECT_EQ(verification.reason, "ok");
  EXPECT_EQ(verification.version, asset.version);

  InstallPlan again;
  ASSERT_TRUE(plan_install(target, asset, false, false, again, error)) << error;
  EXPECT_TRUE(again.deletes.empty());
  EXPECT_TRUE(again.overwrites.empty());
  EXPECT_FALSE(again.has_old_version && again.old_version != asset.version);
}

TEST_F(SkillsTest, PrunesRetiredBooksOnlyWhenAsked) {
  const std::string skills_root = repo_skills_root();
  ASSERT_FALSE(skills_root.empty());
  SkillAsset asset;
  std::string error;
  ASSERT_TRUE(load_skill_asset(skills_root, asset, error)) << error;
  const std::string target = gda::cli::platform::path_join(root_, "installed");
  const std::string retired = gda::cli::platform::path_join(target, "godot-autopilot-tools");
  ASSERT_TRUE(gda::cli::platform::fs_make_directories(retired, error)) << error;
  ASSERT_TRUE(gda::cli::platform::fs_write_file(gda::cli::platform::path_join(retired, "SKILL.md"), "old", error))
      << error;

  InstallPlan kept;
  ASSERT_TRUE(plan_install(target, asset, false, false, kept, error)) << error;
  ASSERT_EQ(kept.stale.size(), 1u);
  InstallResult kept_result;
  ASSERT_TRUE(apply_install(kept, asset, kept_result)) << kept_result.error;
  EXPECT_TRUE(gda::cli::platform::fs_exists(retired));

  InstallPlan pruned;
  ASSERT_TRUE(plan_install(target, asset, false, true, pruned, error)) << error;
  InstallResult pruned_result;
  ASSERT_TRUE(apply_install(pruned, asset, pruned_result)) << pruned_result.error;
  EXPECT_FALSE(gda::cli::platform::fs_exists(retired));
  ASSERT_EQ(pruned_result.retired_removed.size(), 1u);
  EXPECT_EQ(pruned_result.retired_removed[0], "godot-autopilot-tools");
}