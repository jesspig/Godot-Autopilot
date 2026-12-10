#include "util/rid_registry.hpp"

#include <gtest/gtest.h>

#include <string>

TEST(RidHandleHintTest, DistinguishesStoreHandleFromEngineRawRid) {
  const std::string hint =
      godot_autopilot::util::unresolved_rid_hint("space_rid");
  EXPECT_NE(hint.find("GDA RID store handle"), std::string::npos);
  EXPECT_NE(hint.find("engine raw RID"), std::string::npos);
  EXPECT_NE(hint.find("space_rid"), std::string::npos);
}

TEST(RidHandleHintTest, RealHandlerErrorHelperUsesStoreHandleHint) {
  const auto error = godot_autopilot::util::rid_required_error("space_rid");
  const auto *text = error.Find("error");
  ASSERT_NE(text, nullptr);
  ASSERT_TRUE(text->IsString());
  EXPECT_NE(text->GetString().find("GDA RID store handle"), std::string::npos);
  EXPECT_NE(text->GetString().find("engine raw RID"), std::string::npos);
}
