#include <gtest/gtest.h>

#include "util/json_value.hpp"

#include "integration/harness.hpp"

namespace {

using gda_integration::IntegrationHarnessWithAllow;

class KeycodeAliasSuite : public IntegrationHarnessWithAllow {
 public:
  KeycodeAliasSuite() : IntegrationHarnessWithAllow("game_runtime") {}
};

godot_autopilot::util::JsonValue make_args() {
  return godot_autopilot::util::JsonValue(godot_autopilot::util::JsonValue::object_tag);
}

void assert_risk_ack_required(const godot_autopilot::util::JsonValue &result) {
  const auto *code = result.Find("code");
  ASSERT_NE(code, nullptr) << result.Dump();
  ASSERT_TRUE(code->IsString()) << result.Dump();
  EXPECT_EQ(code->GetString(), "risk_ack_required");
  const auto *error = result.Find("error");
  ASSERT_NE(error, nullptr) << result.Dump();
  ASSERT_TRUE(error->IsString()) << result.Dump();
  EXPECT_EQ(error->GetString(),
            "risk acknowledgement required before calling 'game_input'");
}

TEST_F(KeycodeAliasSuite, QueueGameInputPrefixedKeycodeAcceptedToChannel) {
  godot_autopilot::util::JsonValue args = make_args();
  args["type"] = godot_autopilot::util::JsonValue("key");
  args["keycode"] = godot_autopilot::util::JsonValue("KEY_P");
  godot_autopilot::util::JsonValue result = call("queue_game_input", args);
  assert_risk_ack_required(result);
}

TEST_F(KeycodeAliasSuite, QueueGameInputBareKeycodeAcceptedToChannel) {
  godot_autopilot::util::JsonValue args = make_args();
  args["type"] = godot_autopilot::util::JsonValue("key");
  args["keycode"] = godot_autopilot::util::JsonValue("P");
  godot_autopilot::util::JsonValue result = call("queue_game_input", args);
  assert_risk_ack_required(result);
}

} // namespace
