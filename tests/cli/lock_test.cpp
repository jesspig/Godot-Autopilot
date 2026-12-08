#include <gtest/gtest.h>

#include <cstdint>
#include <string>

#include "platform/lock.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"

namespace {

using namespace gda::cli::platform;

std::string temp_root() {
  std::string configured;
  if (env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!fs_current_directory(current, error)) return std::string(".");
  return path_join(current, "gda_test_tmp");
}

std::string scratch_directory(const char* prefix) {
  return path_join(temp_root(), std::string(prefix) + std::to_string(process_current_pid()) + "-" +
                                     std::to_string(clock_now_millis()));
}

class LockTest : public ::testing::Test {
 protected:
  void SetUp() override {
    directory_ = scratch_directory("gda-cli-lock-");
    ASSERT_TRUE(fs_make_directories(directory_, error_)) << error_;
  }

  void TearDown() override {
    fs_remove_tree(directory_, error_);
  }

  std::string path(const char* name) const { return path_join(directory_, name); }

  std::string directory_;
  std::string error_;
};

}  // namespace

TEST(PlatformFileCreate, CreatesOnlyOnceAndKeepsTheFirstPayload) {
  const std::string directory = scratch_directory("gda-cli-create-");
  std::string error;
  ASSERT_TRUE(fs_make_directories(directory, error)) << error;
  const std::string file = path_join(directory, "owner");
  EXPECT_EQ(fs_create_exclusive(file, "111", error), FileCreateResult::Created) << error;
  EXPECT_EQ(fs_create_exclusive(file, "222", error), FileCreateResult::Exists);
  std::string content;
  ASSERT_TRUE(fs_read_file(file, content, error)) << error;
  EXPECT_EQ(content, "111");
  ASSERT_TRUE(fs_remove_tree(directory, error)) << error;
}

TEST(PlatformFileMtime, ReportsATimestampCloseToNow) {
  const std::string directory = scratch_directory("gda-cli-mtime-");
  std::string error;
  ASSERT_TRUE(fs_make_directories(directory, error)) << error;
  const std::string file = path_join(directory, "stamp");
  ASSERT_TRUE(fs_write_file(file, "x", error)) << error;
  std::int64_t modified = 0;
  ASSERT_TRUE(fs_file_mtime_millis(file, modified)) << error;
  EXPECT_LE(modified, clock_now_millis() + 2000);
  EXPECT_GE(modified, clock_now_millis() - 120000);
  std::int64_t missing = 0;
  EXPECT_FALSE(fs_file_mtime_millis(path_join(directory, "absent"), missing));
  ASSERT_TRUE(fs_remove_tree(directory, error)) << error;
}

TEST(PlatformFileReplace, OverwritesTargetAndKeepsABackup) {
  const std::string directory = scratch_directory("gda-cli-replace-");
  std::string error;
  ASSERT_TRUE(fs_make_directories(directory, error)) << error;
  const std::string target = path_join(directory, "registry.json");
  const std::string staged = path_join(directory, "registry.json.tmp");
  const std::string backup = path_join(directory, "registry.json.bak");
  ASSERT_TRUE(fs_write_file(target, "old", error)) << error;
  ASSERT_TRUE(fs_write_file(staged, "new", error)) << error;
  ASSERT_TRUE(fs_replace_file_with_backup(staged, target, backup, error)) << error;
  std::string content;
  ASSERT_TRUE(fs_read_file(target, content, error)) << error;
  EXPECT_EQ(content, "new");
  ASSERT_TRUE(fs_read_file(backup, content, error)) << error;
  EXPECT_EQ(content, "old");
  EXPECT_FALSE(fs_exists(staged));

  ASSERT_TRUE(fs_write_file(staged, "newer", error)) << error;
  ASSERT_TRUE(fs_replace_file(staged, target, error)) << error;
  ASSERT_TRUE(fs_read_file(target, content, error)) << error;
  EXPECT_EQ(content, "newer");
  ASSERT_TRUE(fs_remove_tree(directory, error)) << error;
}

TEST(PlatformFileReplace, LeavesTargetIntactWhenTheSourceIsMissing) {
  const std::string directory = scratch_directory("gda-cli-replace-fail-");
  std::string error;
  ASSERT_TRUE(fs_make_directories(directory, error)) << error;
  const std::string target = path_join(directory, "registry.json");
  ASSERT_TRUE(fs_write_file(target, "old", error)) << error;
  EXPECT_FALSE(fs_replace_file(path_join(directory, "absent.tmp"), target, error));
  EXPECT_FALSE(error.empty());
  std::string content;
  ASSERT_TRUE(fs_read_file(target, content, error)) << error;
  EXPECT_EQ(content, "old");
  ASSERT_TRUE(fs_remove_tree(directory, error)) << error;
}

TEST_F(LockTest, AcquiresRecordsTheOwnerAndReleases) {
  const std::string lock = path("instances.lock");
  const LockAttempt first = lock_acquire(lock, kLockDefaultTimeoutMillis, kLockDefaultStaleMillis);
  ASSERT_EQ(first.outcome, LockOutcome::Acquired) << first.error;
  std::string content;
  ASSERT_TRUE(fs_read_file(lock, content, error_)) << error_;
  EXPECT_EQ(content, std::to_string(process_current_pid()));
  lock_release(lock);
  EXPECT_FALSE(fs_exists(lock));
  EXPECT_EQ(lock_acquire(lock, kLockDefaultTimeoutMillis, kLockDefaultStaleMillis).outcome, LockOutcome::Acquired);
  lock_release(lock);
}

TEST_F(LockTest, ReportsBusyWhileTheOwnerIsAlive) {
  const std::string lock = path("instances.lock");
  ASSERT_EQ(fs_create_exclusive(lock, std::to_string(process_current_pid()), error_), FileCreateResult::Created)
      << error_;
  const LockAttempt attempt = lock_acquire(lock, 200, 0);
  EXPECT_EQ(attempt.outcome, LockOutcome::Busy);
  EXPECT_TRUE(attempt.error.empty());
  lock_release(lock);
}

TEST_F(LockTest, StealsALockFromADeadOwner) {
  const std::string lock = path("instances.lock");
  ASSERT_EQ(fs_create_exclusive(lock, "2147483646", error_), FileCreateResult::Created) << error_;
  const LockAttempt attempt = lock_acquire(lock, 500, 0);
  EXPECT_EQ(attempt.outcome, LockOutcome::Acquired) << attempt.error;
  std::string content;
  ASSERT_TRUE(fs_read_file(lock, content, error_)) << error_;
  EXPECT_EQ(content, std::to_string(process_current_pid()));
  lock_release(lock);
}

TEST_F(LockTest, CreatesMissingParentDirectories) {
  const std::string lock = path_join(path_join(directory_, "nested"), "instances.lock");
  const LockAttempt attempt = lock_acquire(lock, kLockDefaultTimeoutMillis, kLockDefaultStaleMillis);
  EXPECT_EQ(attempt.outcome, LockOutcome::Acquired) << attempt.error;
  EXPECT_TRUE(fs_exists(lock));
  lock_release(lock);
}
