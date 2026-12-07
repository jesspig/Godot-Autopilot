#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/crypto/sha256.hpp"
#include "services/update/apply.hpp"

namespace {

using gda::cli::services::update::ApplyFlags;

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_join(current, "gda_test_tmp");
}

std::string helper_path() {
  std::string executable;
  if (!gda::cli::platform::process_executable_path(executable)) return std::string();
  const std::string name = std::string("gda_cli_process_helper") +
                           (gda::cli::platform::path_separator() == '\\' ? ".exe" : "");
  return gda::cli::platform::path_join(gda::cli::platform::path_parent(executable), name);
}

std::string read_hex(const std::string& path) {
  std::string bytes;
  std::string error;
  gda::cli::platform::fs_read_file(path, bytes, error);
  return gda::cli::services::crypto::sha256_hex(bytes);
}

class ApplyTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = gda::cli::platform::path_join(
        temp_root(), "gda-update-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
                         std::to_string(gda::cli::platform::clock_now_millis()));
    plugin_root_ = gda::cli::platform::path_join(root_, ".godot-autopilot");
    std::string error;
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(plugin_root_, error)) << error;
    const std::string helper = helper_path();
    ASSERT_TRUE(gda::cli::platform::fs_exists(helper)) << "process helper missing";
    std::string bytes;
    ASSERT_TRUE(gda::cli::platform::fs_read_file(helper, bytes, error)) << error;
    target_ = gda::cli::platform::path_join(root_, "gda.exe");
    source_ = gda::cli::platform::path_join(root_, "gda-new.exe");
    ASSERT_TRUE(gda::cli::platform::fs_write_file(target_, bytes, error)) << error;
    std::string tampered = bytes;
    tampered += "updated";
    ASSERT_TRUE(gda::cli::platform::fs_write_file(source_, tampered, error)) << error;
  }

  void TearDown() override {
    std::string error;
    gda::cli::platform::fs_remove_tree(root_, error);
  }

  ApplyFlags flags(const std::string& expected) {
    ApplyFlags value;
    value.source = source_;
    value.target = target_;
    value.expected_version = expected;
    return value;
  }

  std::string root_;
  std::string plugin_root_;
  std::string target_;
  std::string source_;
};

}  // namespace

TEST_F(ApplyTest, ReplacesTheBinaryAndVerifiesTheVersion) {
  const std::string before = read_hex(target_);
  const int code = gda::cli::services::update::apply_update(
      flags("4.7"), plugin_root_, target_, 0);
  EXPECT_EQ(code, 0);
  EXPECT_NE(read_hex(target_), before);
  EXPECT_EQ(read_hex(target_), read_hex(source_));
}

TEST_F(ApplyTest, RollsBackWhenTheVersionDoesNotMatch) {
  const std::string before = read_hex(target_);
  const int code = gda::cli::services::update::apply_update(
      flags("9.9"), plugin_root_, target_, 0);
  EXPECT_EQ(code, 1);
  EXPECT_EQ(read_hex(target_), before);
  const std::string result_path = gda::cli::services::update::update_result_path(plugin_root_);
  std::string text;
  std::string error;
  ASSERT_TRUE(gda::cli::platform::fs_read_file(result_path, text, error)) << error;
  gda::cli::model::JsonValue document;
  std::string parse_error;
  ASSERT_TRUE(gda::cli::model::parse_json(text, document, parse_error)) << parse_error;
  const gda::cli::model::JsonValue* rollback = document.find("rollback");
  ASSERT_NE(rollback, nullptr);
  const gda::cli::model::JsonValue* performed = rollback->find("performed");
  ASSERT_NE(performed, nullptr);
  EXPECT_TRUE(performed->as_boolean());
}

TEST_F(ApplyTest, RejectsSkipVerifyAndMismatchedTargets) {
  ApplyFlags skip = flags("4.7");
  skip.skip_verify = true;
  EXPECT_EQ(gda::cli::services::update::apply_update(skip, plugin_root_, target_,
                                                     0),
            2);
  ApplyFlags wrong_target = flags("4.7");
  wrong_target.target = gda::cli::platform::path_join(root_, "other.exe");
  EXPECT_EQ(gda::cli::services::update::apply_update(wrong_target, plugin_root_, target_,
                                                     0),
            2);
}

TEST_F(ApplyTest, CleansStaleArtifactsBeforeTheNextUpdate) {
  std::string error;
  const std::string stale_new = gda::cli::platform::path_join(root_, ".gda.exe-new-123");
  const std::string stale_old = gda::cli::platform::path_join(root_, "gda.exe.old-123");
  ASSERT_TRUE(gda::cli::platform::fs_write_file(stale_new, "x", error)) << error;
  ASSERT_TRUE(gda::cli::platform::fs_write_file(stale_old, "x", error)) << error;
  std::vector<std::string> removed;
  EXPECT_EQ(gda::cli::services::update::cleanup_stale_update_artifacts(target_, removed), 2);
  EXPECT_FALSE(gda::cli::platform::fs_exists(stale_new));
  EXPECT_FALSE(gda::cli::platform::fs_exists(stale_old));
  EXPECT_EQ(gda::cli::services::update::apply_update(
                flags("4.7"), plugin_root_, target_, 0),
            0);
}
