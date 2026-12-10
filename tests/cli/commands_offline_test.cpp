#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "app/catalog.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/gcp/request.hpp"

namespace {

using namespace gda::cli::app;

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_join(current, "gda_test_tmp");
}

CatalogEntry entry(const std::string& name, const std::string& category, const std::vector<std::string>& tags) {
  CatalogEntry value;
  value.name = name;
  value.description = name + " description";
  value.category = category;
  value.tags = tags;
  return value;
}

class CatalogTest : public ::testing::Test {
 protected:
  void SetUp() override {
    home_ = gda::cli::platform::path_join(
        temp_root(), "gda-catalog-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
                         std::to_string(gda::cli::platform::clock_now_millis()));
    std::string error;
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(home_, error)) << error;
  }

  void TearDown() override {
    std::string error;
    gda::cli::platform::fs_remove_tree(home_, error);
  }

  std::string home_;
};

}  // namespace

TEST_F(CatalogTest, WritesAndReadsTheOfflineCatalog) {
  const std::vector<CatalogEntry> tools = {entry("scene_save", "scene", {"write"}), entry("get_editor_state", "editor", {})};
  CatalogDocument written;
  std::string error;
  ASSERT_TRUE(write_offline_catalog(home_, tools, written, error)) << error;
  EXPECT_EQ(written.tools.size(), 2u);
  EXPECT_EQ(written.hash.size(), 8u);
  EXPECT_TRUE(has_offline_catalog(home_));
  CatalogDocument read;
  ASSERT_TRUE(read_offline_catalog(home_, read, error)) << error;
  EXPECT_EQ(read.hash, written.hash);
  ASSERT_EQ(read.tools.size(), 2u);
  EXPECT_EQ(read.tools[0].name, "scene_save");
}

TEST_F(CatalogTest, RejectsATamperedCatalog) {
  CatalogDocument written;
  std::string error;
  ASSERT_TRUE(write_offline_catalog(home_, {entry("a", "c", {})}, written, error)) << error;
  const std::string file = catalog_path(home_);
  std::string text;
  ASSERT_TRUE(gda::cli::platform::fs_read_file(file, text, error)) << error;
  const std::size_t position = text.find(written.hash);
  ASSERT_NE(position, std::string::npos);
  text.replace(position, written.hash.size(), "00000000");
  ASSERT_TRUE(gda::cli::platform::fs_write_file(file, text, error)) << error;
  CatalogDocument read;
  EXPECT_FALSE(read_offline_catalog(home_, read, error));
  EXPECT_EQ(error, "offline catalog hash mismatch at " + file + "; the file was modified or truncated.");
}

TEST_F(CatalogTest, ReportsAMissingCatalog) {
  CatalogDocument read;
  std::string error;
  EXPECT_FALSE(read_offline_catalog(home_, read, error));
  EXPECT_EQ(error, "no offline catalog at " + catalog_path(home_) +
                       " (run 'gda tool list' against a live instance first).");
}

TEST(CatalogFilter, FiltersByCategoryTagsAndText) {
  const std::vector<CatalogEntry> tools = {entry("scene_save", "scene", {"write", "disk"}),
                                           entry("scene_tree", "scene", {}),
                                           entry("get_editor_state", "editor", {"read"})};
  CatalogQuery by_category;
  by_category.category = "scene";
  EXPECT_EQ(filter_catalog_entries(tools, by_category).size(), 2u);

  CatalogQuery by_tags;
  by_tags.tags = {"write"};
  EXPECT_EQ(filter_catalog_entries(tools, by_tags).size(), 1u);

  CatalogQuery by_text;
  by_text.text = "EDITOR_STATE";
  const std::vector<CatalogEntry> matched = filter_catalog_entries(tools, by_text);
  ASSERT_EQ(matched.size(), 1u);
  EXPECT_EQ(matched[0].name, "get_editor_state");

  CatalogQuery limited;
  limited.limit = 1;
  EXPECT_EQ(filter_catalog_entries(tools, limited).size(), 1u);

  EXPECT_EQ(catalog_categories(tools).size(), 2u);
  EXPECT_EQ(catalog_categories(tools)[0], "editor");
}

TEST(GcpFrames, BuildsSortedParamsWithDeadline) {
  const std::string frame = gda::cli::services::gcp::build_request_frame(
      "catalog.list", {{"limit", "4096"}, {"category", "scene"}}, "inst", 1234, "gda-1");
  EXPECT_TRUE(frame.rfind("{\"v\":1,\"kind\":\"request\",\"id\":\"gda-1\",\"instance_id\":\"inst\",\"method\":\"catalog.list\"", 0) == 0)
      << frame;
  EXPECT_TRUE(frame.find("\"params\":[{\"key\":\"category\",\"value\":\"scene\"},{\"key\":\"limit\",\"value\":\"4096\"}]") !=
              std::string::npos)
      << frame;
  EXPECT_TRUE(frame.find("\"deadline_ms\":1234") != std::string::npos) << frame;
  const std::string marker = "\"traceparent\":\"";
  const std::size_t trace_at = frame.find(marker);
  ASSERT_NE(trace_at, std::string::npos) << frame;
  const std::size_t value_at = trace_at + marker.size();
  const std::size_t value_end = frame.find('"', value_at);
  ASSERT_NE(value_end, std::string::npos) << frame;
  const std::string traceparent = frame.substr(value_at, value_end - value_at);
  ASSERT_EQ(traceparent.size(), 55u) << traceparent;
  EXPECT_EQ(traceparent.compare(0, 3, "00-"), 0) << traceparent;
  EXPECT_EQ(traceparent[35], '-') << traceparent;
  EXPECT_EQ(traceparent.compare(52, 3, "-01"), 0) << traceparent;
  for (std::size_t index = 3; index < traceparent.size(); ++index) {
    if (index == 35 || index >= 52) continue;
    const char ch = traceparent[index];
    EXPECT_TRUE((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f')) << traceparent;
  }
}

TEST(GcpFrames, ParsesResponsesAndExtractsResults) {
  const std::string frame =
      "{\"v\":1,\"kind\":\"response\",\"id\":\"r-1\",\"status\":\"ok\",\"method\":\"hello\","
      "\"params\":[{\"key\":\"result\",\"value\":\"{\\\"instance_id\\\":\\\"i-1\\\"}\"}]}";
  gda::cli::services::gcp::Response response;
  ASSERT_TRUE(gda::cli::services::gcp::parse_response(frame, response));
  EXPECT_EQ(response.status, "ok");
  EXPECT_EQ(response.method, "hello");
  gda::cli::model::JsonValue result;
  ASSERT_TRUE(gda::cli::services::gcp::extract_result(response, result));
  ASSERT_NE(result.find("instance_id"), nullptr);
  EXPECT_EQ(result.find("instance_id")->as_string(), "i-1");
  std::string message;
  EXPECT_FALSE(gda::cli::services::gcp::response_failed(response, message));

  const std::string failed =
      R"({"v":1,"kind":"response","id":"r-2","status":"error","method":"catalog.list","error":7,"error_message":"nope"})";
  gda::cli::services::gcp::Response failure;
  ASSERT_TRUE(gda::cli::services::gcp::parse_response(failed, failure));
  ASSERT_TRUE(gda::cli::services::gcp::response_failed(failure, message));
  EXPECT_EQ(message, "native request catalog.list failed (status error, code 7): nope.");
}
