#include "tools/domains/resource/remove_result.hpp"

#include <gtest/gtest.h>

using godot_autopilot::resource_ops_detail::RemoveDisposition;
using godot_autopilot::resource_ops_detail::classify_remove_disposition;
using godot_autopilot::resource_ops_detail::disposition_deletes;
using godot_autopilot::resource_ops_detail::stamp_dependents;
using godot_autopilot::resource_ops_detail::stamp_remove_result;
using godot_autopilot::resource_ops_detail::trash_unavailable_error;

TEST(RemoveDeleteSemanticsTest, TrashFailureIsTrashUnavailableAndSkipsDeletion) {
  const RemoveDisposition disposition =
      classify_remove_disposition(true, false);
  EXPECT_EQ(disposition, RemoveDisposition::kTrashUnavailable);
  EXPECT_FALSE(disposition_deletes(disposition));
}

TEST(RemoveDeleteSemanticsTest, MissingOsIsTrashUnavailable) {
  const RemoveDisposition disposition =
      classify_remove_disposition(false, false);
  EXPECT_EQ(disposition, RemoveDisposition::kTrashUnavailable);
  EXPECT_FALSE(disposition_deletes(disposition));
}

TEST(RemoveDeleteSemanticsTest, TrashUnavailableReturnsStructuredErrorWithoutDeletion) {
  const godot_autopilot::util::JsonValue error =
      trash_unavailable_error("res://asset.tres", 3);
  const godot_autopilot::util::JsonValue *code = error.Find("code");
  ASSERT_NE(code, nullptr);
  ASSERT_TRUE(code->IsString());
  EXPECT_EQ(code->GetString(), "trash_unavailable");

  const godot_autopilot::util::JsonValue *details = error.Find("structured_error");
  ASSERT_NE(details, nullptr);
  const godot_autopilot::util::JsonValue *trashed = details->Find("trashed");
  ASSERT_NE(trashed, nullptr);
  EXPECT_FALSE(trashed->GetBool());
  const godot_autopilot::util::JsonValue *permanent = details->Find("permanent");
  ASSERT_NE(permanent, nullptr);
  EXPECT_FALSE(permanent->GetBool());
  const godot_autopilot::util::JsonValue *count = details->Find("dependent_count");
  ASSERT_NE(count, nullptr);
  EXPECT_EQ(count->GetInt(), 3);
}

TEST(RemoveDeleteSemanticsTest, TrashFailureKeepsEngineErrorCode) {
  const godot_autopilot::util::JsonValue error =
      trash_unavailable_error("res://asset.tres", 1, 5);
  const godot_autopilot::util::JsonValue *code = error.Find("engine_error_code");
  ASSERT_NE(code, nullptr);
  EXPECT_EQ(code->GetInt(), 5);
  const godot_autopilot::util::JsonValue *details = error.Find("structured_error");
  ASSERT_NE(details, nullptr);
  const godot_autopilot::util::JsonValue *structured_code =
      details->Find("engine_error_code");
  ASSERT_NE(structured_code, nullptr);
  EXPECT_EQ(structured_code->GetInt(), 5);
  EXPECT_EQ(error.Find("result"), nullptr);
}

TEST(RemoveDeleteSemanticsTest, TrashSuccessReportsTrashedNotPermanent) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  stamp_remove_result(result, classify_remove_disposition(true, true));
  const godot_autopilot::util::JsonValue *trashed = result.Find("trashed");
  ASSERT_NE(trashed, nullptr);
  EXPECT_TRUE(trashed->GetBool());
  const godot_autopilot::util::JsonValue *permanent = result.Find("permanent");
  ASSERT_NE(permanent, nullptr);
  EXPECT_FALSE(permanent->GetBool());
}

TEST(RemoveDeleteSemanticsTest, ForceResultKeepsDependentCountAndDependents) {
  godot_autopilot::util::JsonValue dependents(godot_autopilot::util::JsonValue::array_tag);
  dependents.PushBack(godot_autopilot::util::JsonValue("res://a.tscn"));
  dependents.PushBack(godot_autopilot::util::JsonValue("res://b.tres"));
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  stamp_dependents(result, dependents, 2);

  const godot_autopilot::util::JsonValue *count = result.Find("dependent_count");
  ASSERT_NE(count, nullptr);
  EXPECT_EQ(count->GetInt(), 2);
  const godot_autopilot::util::JsonValue *listed = result.Find("dependents");
  ASSERT_NE(listed, nullptr);
  ASSERT_TRUE(listed->IsArray());
  EXPECT_EQ(listed->Size(), 2u);
}
