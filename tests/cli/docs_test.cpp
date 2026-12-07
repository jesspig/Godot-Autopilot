#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/docs/api.hpp"
#include "services/docs/search.hpp"
#include "services/docs/store.hpp"

namespace {

using namespace gda::cli::services::docs;

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_join(current, "gda_test_tmp");
}

std::string fixture_text() {
  std::string directory = gda::cli::platform::path_absolute(".");
  for (int level = 0; level < 5; ++level) {
    const std::string candidate =
        gda::cli::platform::path_join(gda::cli::platform::path_join(directory, "tests"), "data/docs_fixture_4_7.json");
    std::string text;
    std::string error;
    if (gda::cli::platform::fs_read_file(candidate, text, error)) return text;
    directory = gda::cli::platform::path_parent(directory);
  }
  return std::string();
}

class DocsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const std::string text = fixture_text();
    ASSERT_FALSE(text.empty()) << "docs fixture not found";
    std::string error;
    ASSERT_TRUE(parse_dump(text, index_, error)) << error;
    root_ = gda::cli::platform::path_join(
        temp_root(), "gda-docs-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
                         std::to_string(gda::cli::platform::clock_now_millis()));
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(root_, error)) << error;
  }

  void TearDown() override {
    std::string error;
    gda::cli::platform::fs_remove_tree(root_, error);
  }

  ApiIndex index_;
  std::string root_;
};

}  // namespace

TEST_F(DocsTest, ParsesClassesEntriesAndSignatures) {
  EXPECT_EQ(index_.header.major, 4);
  EXPECT_EQ(index_.header.minor, 7);
  EXPECT_EQ(index_.header.status, "stable");
  EXPECT_EQ(index_.classes.size(), 1u);
  EXPECT_EQ(index_.builtins.size(), 1u);
  EXPECT_EQ(index_.global_scope.name, "@GlobalScope");
  bool method_found = false;
  bool enum_found = false;
  bool constant_found = false;
  bool utility_found = false;
  for (const Entry& entry : index_.entries) {
    if (entry.name == "add_child") {
      method_found = true;
      EXPECT_EQ(entry.signature, "add_child(node: Node)");
      EXPECT_EQ(entry.summary, "Adds a node.");
      EXPECT_EQ(entry.class_name, "Node");
    }
    if (entry.name == "ProcessMode") {
      enum_found = true;
      EXPECT_EQ(entry.summary, "PROCESS_MODE_INHERIT, PROCESS_MODE_PAUSABLE");
    }
    if (entry.name == "NOTIFICATION_READY") {
      constant_found = true;
      EXPECT_EQ(entry.signature, "NOTIFICATION_READY = 13");
    }
    if (entry.name == "print") {
      utility_found = true;
      EXPECT_EQ(entry.class_name, "@GlobalScope");
    }
  }
  EXPECT_TRUE(method_found);
  EXPECT_TRUE(enum_found);
  EXPECT_TRUE(constant_found);
  EXPECT_TRUE(utility_found);
  const ApiClass* node = get_api_class(index_, "node");
  ASSERT_NE(node, nullptr);
  EXPECT_EQ(node->name, "Node");
}

TEST_F(DocsTest, ScoresAndLimitsSearchResults) {
  const SearchResult by_name = search_docs(index_, "name", std::string(), std::string(), 20);
  ASSERT_GE(by_name.total, 2);
  EXPECT_EQ(by_name.results[0].entry.name, "name");
  EXPECT_EQ(by_name.results[0].score, 100);
  const SearchResult limited = search_docs(index_, "name", std::string(), std::string(), 1);
  EXPECT_EQ(limited.results.size(), 1u);
  EXPECT_EQ(limited.total, by_name.total);
  const SearchResult by_kind = search_docs(index_, "name", std::string(), "property", 20);
  ASSERT_EQ(by_kind.total, 1);
  const SearchResult empty = search_docs(index_, "  ", std::string(), std::string(), 20);
  EXPECT_EQ(empty.total, 0);
}

TEST_F(DocsTest, BuildsClassViewsAndMemberFilters) {
  const ApiClass* node = get_api_class(index_, "Node");
  ASSERT_NE(node, nullptr);
  const std::vector<ClassMember> members = class_members(*node);
  ASSERT_EQ(members.size(), 8u);
  EXPECT_EQ(members[0].section, "methods");
  EXPECT_EQ(members[0].entry.name, "add_child");
  bool class_found = false;
  const std::vector<ClassMember> signal = resolve_member(index_, "Node", "ready", std::string(), class_found);
  EXPECT_TRUE(class_found);
  ASSERT_EQ(signal.size(), 1u);
  EXPECT_EQ(signal[0].entry.kind, EntryKind::kSignal);
  const std::vector<ClassMember> wrong_kind = resolve_member(index_, "Node", "ready", "method", class_found);
  EXPECT_TRUE(wrong_kind.empty());
  const std::vector<ClassMember> constant =
      resolve_member(index_, "Node", "PROCESS_MODE_PAUSABLE", std::string(), class_found);
  ASSERT_EQ(constant.size(), 1u);
  EXPECT_EQ(constant[0].entry.signature, "ProcessMode.PROCESS_MODE_PAUSABLE = 1");
}

TEST_F(DocsTest, RoundTripsBucketsAndListsThemInOrder) {
  DocsMeta meta;
  meta.engine.major = 4;
  meta.engine.minor = 7;
  meta.engine.patch = 0;
  meta.engine.status = "stable";
  meta.engine.full_name = "4.7.stable.official";
  meta.source_binary = "godot";
  meta.synced_at = "2026-12-08T00:00:00.000Z";
  const std::string text = fixture_text();
  DocsMeta written;
  std::string error;
  ASSERT_TRUE(write_docs_bucket(root_, "4.7", text, meta, written, error)) << error;
  EXPECT_EQ(written.sha256.size(), 64u);
  EXPECT_DOUBLE_EQ(written.bytes, static_cast<double>(text.size()));
  DocsBucket bucket;
  ASSERT_TRUE(read_docs_bucket(root_, "4.7", bucket));
  EXPECT_EQ(bucket.meta.engine.full_name, "4.7.stable.official");
  DocsMeta dev;
  dev.engine.major = 4;
  dev.engine.minor = 8;
  dev.engine.status = "dev";
  ASSERT_TRUE(write_docs_bucket(root_, "4.8-dev", text, dev, written, error)) << error;
  const std::vector<DocsBucketSummary> buckets = list_docs_buckets(root_);
  ASSERT_EQ(buckets.size(), 2u);
  EXPECT_EQ(buckets[0].key, "4.7");
  EXPECT_EQ(buckets[1].key, "4.8-dev");
  EXPECT_FALSE(valid_bucket_key("4"));
  EXPECT_FALSE(valid_bucket_key("4.7-Beta"));
  EXPECT_TRUE(valid_bucket_key("4.7-beta1"));
  const std::vector<std::string> removed = clear_docs_buckets(root_, {"4.7", "9.9"});
  ASSERT_EQ(removed.size(), 1u);
  EXPECT_EQ(removed[0], "4.7");
  EXPECT_EQ(list_docs_buckets(root_).size(), 1u);
}
