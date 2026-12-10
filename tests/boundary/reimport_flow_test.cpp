#include "tools/domains/resource/reimport_flow.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using godot_autopilot::resource_ops_detail::clamp_import_wait_ms;
using godot_autopilot::resource_ops_detail::import_state_is_terminal;
using godot_autopilot::resource_ops_detail::import_wait_should_continue;
using godot_autopilot::resource_ops_detail::plan_reimport_scan;
using godot_autopilot::resource_ops_detail::reimport_sidecar_path;

TEST(ReimportFlowTest, SidecarPathAppendImport) {
  EXPECT_EQ(reimport_sidecar_path("res://assets/icon.png"),
            "res://assets/icon.png.import");
}

TEST(ReimportFlowTest, NewFileWithoutSidecarRequiresScan) {
  std::vector<std::string> paths{"res://assets/new.png"};
  const auto plan = plan_reimport_scan(paths, [](const std::string &) { return false; });
  EXPECT_TRUE(plan.needs_scan);
  EXPECT_EQ(plan.without_sidecar, 1);
  EXPECT_EQ(plan.total, 1);
}

TEST(ReimportFlowTest, AlreadyImportedFileNeedsNoScan) {
  std::vector<std::string> paths{"res://assets/old.png"};
  const auto plan = plan_reimport_scan(paths, [](const std::string &) { return true; });
  EXPECT_FALSE(plan.needs_scan);
  EXPECT_EQ(plan.without_sidecar, 0);
}

TEST(ReimportFlowTest, MixedBatchScansOnlyWhenAnyNewFile) {
  std::vector<std::string> paths{"res://a/old.png", "res://a/new.png"};
  const auto plan = plan_reimport_scan(paths, [](const std::string &p) {
    return p == "res://a/old.png.import";
  });
  EXPECT_TRUE(plan.needs_scan);
  EXPECT_EQ(plan.without_sidecar, 1);
  EXPECT_EQ(plan.total, 2);
}

TEST(ReimportFlowTest, ImportTerminalStates) {
  EXPECT_TRUE(import_state_is_terminal("imported"));
  EXPECT_TRUE(import_state_is_terminal("missing"));
  EXPECT_FALSE(import_state_is_terminal("pending"));
  EXPECT_FALSE(import_wait_should_continue("imported", 0, 3000));
  EXPECT_FALSE(import_wait_should_continue("missing", 0, 3000));
  EXPECT_TRUE(import_wait_should_continue("pending", 100, 3000));
  EXPECT_FALSE(import_wait_should_continue("pending", 3000, 3000));
}

TEST(ReimportFlowTest, WaitTimeoutClamped) {
  EXPECT_EQ(clamp_import_wait_ms(-5), 0);
  EXPECT_EQ(clamp_import_wait_ms(1200), 1200);
  EXPECT_EQ(clamp_import_wait_ms(999999), 10000);
}
