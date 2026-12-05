#include "tools/base/batch_verdict.hpp"

#include <gtest/gtest.h>

#include "util/json_value.hpp"

using godot_autopilot::batch_detail::op_succeeded;
using godot_autopilot::batch_detail::stamp_rollback_skipped;

namespace {
godot_autopilot::util::JsonValue make(const char *key, const char *val) {
  godot_autopilot::util::JsonValue j(godot_autopilot::util::JsonValue::object_tag);
  j[key] = godot_autopilot::util::JsonValue(val);
  return j;
}
} // namespace

TEST(BatchVerdictTest, PlainOkSucceeds) {
  EXPECT_TRUE(op_succeeded(make("result", "ok")));
}

TEST(BatchVerdictTest, TopLevelErrorFails) {
  EXPECT_FALSE(op_succeeded(make("error", "boom")));
}

TEST(BatchVerdictTest, StructuredErrorFailsWithoutTopLevelError) {
  godot_autopilot::util::JsonValue j(godot_autopilot::util::JsonValue::object_tag);
  godot_autopilot::util::JsonValue se(godot_autopilot::util::JsonValue::object_tag);
  se["code"] = godot_autopilot::util::JsonValue("backend_down");
  j["structured_error"] = std::move(se);
  EXPECT_FALSE(op_succeeded(j));
}

TEST(BatchVerdictTest, RuntimeErrorFails) {
  godot_autopilot::util::JsonValue j(godot_autopilot::util::JsonValue::object_tag);
  j["runtime_error"] = godot_autopilot::util::JsonValue(true);
  EXPECT_FALSE(op_succeeded(j));
}

TEST(BatchVerdictTest, SnapshotFailureReportsNoRollbackAndReason) {
  godot_autopilot::util::JsonValue j(godot_autopilot::util::JsonValue::object_tag);
  stamp_rollback_skipped(j, "undo snapshot failed");

  const godot_autopilot::util::JsonValue *rolled = j.Find("rolled_back");
  ASSERT_NE(rolled, nullptr);
  EXPECT_EQ(rolled->GetInt(), 0);
  const godot_autopilot::util::JsonValue *reason =
      j.Find("rollback_skipped_reason");
  ASSERT_NE(reason, nullptr);
  EXPECT_EQ(reason->GetString(), "undo snapshot failed");
}
