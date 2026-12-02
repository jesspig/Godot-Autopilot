#include <gtest/gtest.h>

#include <string>

#include "tools/base/confirmation.hpp"
#include "tools/base/tool_spec.hpp"

using godot_autopilot::SideEffect;
using godot_autopilot::confirmation::provided;
using godot_autopilot::confirmation::required;
using godot_autopilot::confirmation::required_for;
using godot_autopilot::confirmation::risk_ack;
using godot_autopilot::risk::describe;
using godot_autopilot::util::JsonValue;

namespace {

JsonValue object() { return JsonValue(JsonValue::object_tag); }

} // namespace

TEST(ConfirmationTest, RequiredForHighRiskSideEffects) {
  EXPECT_FALSE(required_for(SideEffect::None));
  EXPECT_FALSE(required_for(SideEffect::WritesFile));
  EXPECT_FALSE(required_for(SideEffect::WritesScene));
  EXPECT_TRUE(required_for(SideEffect::Destructive));
  EXPECT_TRUE(required_for(SideEffect::Process));
  EXPECT_TRUE(required_for(SideEffect::CodeExecute));
  EXPECT_TRUE(required_for(SideEffect::GameRuntime));
  EXPECT_TRUE(required_for(static_cast<SideEffect>(99)));
}

TEST(ConfirmationTest, ProvidedReadsOnlyBooleanConfirmArgument) {
  JsonValue missing = object();
  JsonValue false_value = object();
  false_value["confirm"] = JsonValue(false);
  JsonValue true_value = object();
  true_value["confirm"] = JsonValue(true);
  JsonValue string_value = object();
  string_value["confirm"] = JsonValue(std::string("true"));
  EXPECT_FALSE(provided(missing));
  EXPECT_FALSE(provided(false_value));
  EXPECT_TRUE(provided(true_value));
  EXPECT_FALSE(provided(string_value));
  EXPECT_FALSE(provided(JsonValue("confirm")));
}

TEST(ConfirmationTest, DescriptorDerivesSixFields) {
  JsonValue args = object();
  args["path"] = JsonValue(std::string("res://project/scene.tscn"));
  const godot_autopilot::risk::Descriptor d =
      describe("os_file_delete", SideEffect::Destructive, args);
  EXPECT_EQ(d.side_effect, SideEffect::Destructive);
  EXPECT_FALSE(d.reversible);
  EXPECT_EQ(d.target_param, "res://project/scene.tscn");
  EXPECT_FALSE(d.reason.empty());
  EXPECT_FALSE(d.recovery.empty());

  const JsonValue json = godot_autopilot::risk::to_json(d);
  const char *keys[] = {"side_effect", "reversible", "target_param",
                        "scope_param", "reason", "recovery"};
  for (const char *key : keys) {
    ASSERT_NE(json.Find(key), nullptr) << key;
  }
  EXPECT_TRUE(json.Find("reversible")->IsBool());
}

TEST(ConfirmationTest, ScopeEvaluatorsCoverFourDomains) {
  JsonValue args = object();
  args["node_path"] = JsonValue(std::string("Player"));
  args["resource_path"] = JsonValue(std::string("res://a.tres"));
  args["game_id"] = JsonValue(std::string("game-1"));
  EXPECT_EQ(describe("scene_node_remove", SideEffect::WritesScene, args).target_param,
            "Player");
  EXPECT_EQ(describe("resource_save", SideEffect::WritesFile, args).target_param,
            "res://a.tres");
  EXPECT_EQ(describe("game_stop", SideEffect::GameRuntime, args).target_param,
            "game-1");
  EXPECT_TRUE(describe("script_run", SideEffect::CodeExecute, args).target_param.empty());
}

TEST(ConfirmationTest, AckPayloadCarriesSixFieldsAndArgumentMethod) {
  JsonValue args = object();
  args["path"] = JsonValue(std::string("res://a.txt"));
  const JsonValue result = risk_ack("os_file_delete", SideEffect::Destructive, args);
  const JsonValue *code = result.Find("code");
  ASSERT_NE(code, nullptr);
  EXPECT_EQ(code->GetString(), "risk_ack_required");
  EXPECT_TRUE(result.Find("risk")->IsObject());
  EXPECT_NE(result.Find("risk")->Find("target_param"), nullptr);
  EXPECT_NE(result.Find("ack")->GetString().find("confirm=true"), std::string::npos);
  EXPECT_TRUE(result.Find("confirm_required")->GetBool());
  EXPECT_TRUE(required("os_file_delete", SideEffect::Destructive, args));
  args["confirm"] = JsonValue(true);
  EXPECT_FALSE(required("os_file_delete", SideEffect::Destructive, args));
}

TEST(ConfirmationTest, InnerToolAlwaysProducesRiskReminder) {
  bool called = false;
  godot_autopilot::ToolSpec spec =
      godot_autopilot::ToolSpec::builder()
          .name("os_file_delete")
          .side_effect(SideEffect::Destructive)
          .handler([&called](const JsonValue &) {
            called = true;
            return object();
          })
          .build();
  const auto tool = godot_autopilot::make_spec_tool(std::move(spec));
  JsonValue args = object();
  const JsonValue reminded = tool->execute(args);
  ASSERT_NE(reminded.Find("code"), nullptr);
  EXPECT_EQ(reminded.Find("code")->GetString(), "risk_ack_required");
  EXPECT_FALSE(called);
  args["confirm"] = JsonValue(true);
  const JsonValue accepted = tool->execute(args);
  EXPECT_EQ(accepted.Find("code"), nullptr);
  EXPECT_TRUE(called);
}

TEST(ConfirmationTest, UnknownToolFailsClosed) {
  JsonValue args = object();
  EXPECT_TRUE(required("", SideEffect::None, args));
  const JsonValue result = risk_ack("", SideEffect::None, args);
  EXPECT_EQ(result.Find("code")->GetString(), "risk_ack_required");
  EXPECT_FALSE(result.Find("risk")->Find("reversible")->GetBool());
  args["confirm"] = JsonValue(true);
  EXPECT_FALSE(required("", SideEffect::None, args));
}
