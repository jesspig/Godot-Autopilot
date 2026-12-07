#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/lock.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/crypto/sha256.hpp"
#include "services/store/cache.hpp"
#include "services/store/registry.hpp"
#include "services/store/tasks.hpp"

namespace {

using namespace gda::cli::services::store;

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_join(current, "gda_test_tmp");
}

std::string fixture_dir() { return gda::cli::platform::path_join(temp_root(), "gda-store-fixture"); }

class StoreTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = gda::cli::platform::path_join(
        temp_root(), "gda-store-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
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

TEST(Sha256Digest, MatchesKnownVectors) {
  EXPECT_EQ(gda::cli::services::crypto::sha256_hex(""),
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  EXPECT_EQ(gda::cli::services::crypto::sha256_hex("abc"),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  EXPECT_EQ(gda::cli::services::crypto::sha256_hex(std::string(1000, 'a')).size(), 64u);
}

TEST_F(StoreTest, RegistryRoundTripsAndPreservesUnknownFields) {
  const std::string document =
      std::string(R"({"version":1,"instances":[{"id":"p1","project":"P","port":7001,"pid":)") +
      std::to_string(gda::cli::platform::process_current_pid()) +
      R"(,"startedAt":"2026-01-01T00:00:00.000Z","headless":false,"godot":"godot","log":"l","unknown_field":{"a":1}}]})";
  std::string error;
  ASSERT_TRUE(gda::cli::platform::fs_write_file(registry_path(root_), document, error)) << error;
  RegistryData data;
  ASSERT_EQ(registry_load(root_, data, error), RegistryStatus::kOk) << error;
  ASSERT_EQ(data.instances.size(), 1u);
  EXPECT_EQ(data.instances[0].project_path, "P");
  EXPECT_EQ(data.instances[0].instance_port, 7001);
  EXPECT_FALSE(data.instances[0].api_available);
  ASSERT_EQ(registry_save(root_, data, error), RegistryStatus::kOk) << error;
  std::string text;
  ASSERT_TRUE(gda::cli::platform::fs_read_file(registry_path(root_), text, error)) << error;
  EXPECT_NE(text.find("unknown_field"), std::string::npos) << text;
  EXPECT_NE(text.find("projectPath"), std::string::npos) << text;
  EXPECT_NE(text.find("apiAvailable"), std::string::npos) << text;
}

TEST_F(StoreTest, RegistryPrunesDeadInstances) {
  const std::string document =
      R"({"version":1,"instances":[{"id":"gone","project":"P","port":1,"pid":2147483646,"startedAt":"","headless":true,"godot":"g","log":"l"}]})";
  std::string error;
  ASSERT_TRUE(gda::cli::platform::fs_write_file(registry_path(root_), document, error)) << error;
  RegistryData data;
  ASSERT_EQ(registry_load(root_, data, error), RegistryStatus::kOk) << error;
  EXPECT_TRUE(data.instances.empty());
  std::string text;
  ASSERT_TRUE(gda::cli::platform::fs_read_file(registry_path(root_), text, error)) << error;
  EXPECT_EQ(text.find("gone"), std::string::npos) << text;
}

TEST_F(StoreTest, RegistryReportsABusyLock) {
  std::string error;
  const gda::cli::platform::LockAttempt held =
      gda::cli::platform::lock_acquire(registry_lock_path(root_), 0, 10000);
  ASSERT_EQ(held.outcome, gda::cli::platform::LockOutcome::Acquired) << held.error;
  RegistryData data;
  const RegistryStatus status = registry_save(root_, data, error);
  gda::cli::platform::lock_release(registry_lock_path(root_));
  EXPECT_EQ(status, RegistryStatus::kBusy);
  EXPECT_EQ(error, "registry lock busy");
}

TEST_F(StoreTest, TasksRecordListAndRemove) {
  gda::cli::model::JsonValue args = gda::cli::model::JsonValue::object();
  args.set("path", gda::cli::model::JsonValue::string("res://x.tscn"));
  TaskRecord record;
  record.task_id = "task-1";
  record.tool = "scene_save";
  record.args_hash = args_hash(args);
  record.started_at = "2026-12-08T00:00:00.000Z";
  record.port = 7001;
  record.instance_id = "p1";
  record.status = "completed";
  std::string error;
  ASSERT_TRUE(record_task(root_, record, error)) << error;
  EXPECT_EQ(record.args_hash.size(), 16u);
  const std::vector<TaskEntry> tasks = list_tasks(root_);
  ASSERT_EQ(tasks.size(), 1u);
  EXPECT_EQ(tasks[0].record.task_id, "task-1");
  EXPECT_EQ(tasks[0].record.args_hash, record.args_hash);
  EXPECT_TRUE(is_terminal_status(tasks[0].record.status));
  EXPECT_TRUE(remove_task(root_, "task-1"));
  EXPECT_TRUE(list_tasks(root_).empty());
}

TEST_F(StoreTest, CacheWritesListsAndCleans) {
  CacheManifest manifest;
  manifest.artifact = "plugin";
  manifest.version = "0.3.8-dev";
  manifest.source = "builtin";
  manifest.asset = "addons.zip";
  manifest.sha256 = std::string(64, 'a');
  manifest.size = 128.0;
  manifest.fetched_at = "2026-12-08T00:00:00.000Z";
  manifest.builtin = true;
  std::string error;
  ASSERT_TRUE(write_cache_manifest(root_, manifest, error)) << error;
  const std::vector<CacheManifest> manifests = list_cache_manifests(root_);
  ASSERT_EQ(manifests.size(), 1u);
  EXPECT_EQ(manifests[0].artifact, "plugin");
  EXPECT_TRUE(manifests[0].builtin);
  const CacheCleanResult cleaned = clean_cache(root_);
  EXPECT_GE(cleaned.removed, 1);
  EXPECT_TRUE(list_cache_manifests(root_).empty());
}

TEST_F(StoreTest, WritesTheBidirectionalRegistryFixture) {
  const std::string directory = fixture_dir();
  std::string error;
  gda::cli::platform::fs_remove_tree(directory, error);
  ASSERT_TRUE(gda::cli::platform::fs_make_directories(directory, error)) << error;
  RegistryData data;
  RegistryEntry entry;
  entry.id = "fixture-1";
  entry.project = gda::cli::platform::path_join(directory, "project");
  entry.project_path = entry.project;
  entry.port = 7100;
  entry.instance_port = 7100;
  entry.pid = gda::cli::platform::process_current_pid();
  entry.started_at = "2026-12-08T00:00:00.000Z";
  entry.headless = true;
  entry.godot = "godot";
  entry.log = gda::cli::platform::path_join(directory, "editor.log");
  entry.raw = gda::cli::model::JsonValue::object();
  entry.raw.set("unknown_field", gda::cli::model::JsonValue::string("keep-me"));
  data.instances.push_back(entry);
  ASSERT_EQ(registry_save(directory, data, error), RegistryStatus::kOk) << error;
  std::string text;
  ASSERT_TRUE(gda::cli::platform::fs_read_file(registry_path(directory), text, error)) << error;
  EXPECT_NE(text.find("keep-me"), std::string::npos) << text;
}
