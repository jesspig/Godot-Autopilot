#include <gtest/gtest.h>

#include <string>

#include "tools/base/confirmation.hpp"
#include "tools/base/tool_spec.hpp"
#include "tools/domains/editor/editor_safety.hpp"
#include "tools/domains/editor/editor_tools.hpp"
#include "util/error_util.hpp"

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
  EXPECT_EQ(json.Find("side_effect")->GetString(), "destructive");
  EXPECT_EQ(json.Find("target_param")->GetString(), "res://project/scene.tscn");
  const JsonValue* scope = json.Find("scope_param");
  if (scope != nullptr && scope->IsString()) EXPECT_EQ(scope->GetString(), d.scope_param);
  EXPECT_EQ(json.Find("reason")->GetString(), d.reason);
  EXPECT_EQ(json.Find("recovery")->GetString(), d.recovery);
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

TEST(ConfirmationTest, SpecToolPassesConfirmToEditorReloadSecondaryGate) {
  bool called = false;
  godot_autopilot::ToolSpec spec =
      godot_autopilot::ToolSpec::builder()
          .name("editor_scene_control")
          .desc("Control the editor scene lifecycle")
          .category("Editor")
          .side_effect(SideEffect::ModifiesWindow)
          .params(godot_autopilot::editor_tools::kEditorSceneControlParams)
          .raw_schema(godot_autopilot::schema::build_action_schema(
              godot_autopilot::editor_tools::kEditorSceneControlActions,
              godot_autopilot::editor_tools::kEditorSceneControlParams,
              "Scene lifecycle action: create|open|close|reload|play|stop"))
          .handler([&called](const JsonValue &args) {
            called = true;
            const JsonValue *action = args.Find("action");
            const JsonValue *discard = args.Find("discard_unsaved");
            const JsonValue *confirm = args.Find("confirm");
            if (action == nullptr || !action->IsString() ||
                action->GetString() != "reload") {
              return godot_autopilot::util::error_json("invalid action");
            }
            const bool discard_bool =
                discard != nullptr && discard->IsBool() && discard->GetBool();
            const bool confirm_bool =
                confirm != nullptr && confirm->IsBool() && confirm->GetBool();
            if (godot_autopilot::editor_safety::check_reload_discard(
                    true, discard_bool, confirm_bool) !=
                godot_autopilot::editor_safety::ReloadDiscardFailure::kNone) {
              JsonValue error = godot_autopilot::util::error_json(
                  "scene has unsaved changes");
              error["code"] = JsonValue(std::string("confirmation_required"));
              error["confirm_required"] = JsonValue(true);
              return error;
            }
            return godot_autopilot::util::ok_result(JsonValue(std::string("reloaded")));
          })
          .build();
  const auto tool = godot_autopilot::make_spec_tool(std::move(spec));

  JsonValue without_confirm = object();
  without_confirm["action"] = JsonValue(std::string("reload"));
  without_confirm["discard_unsaved"] = JsonValue(true);
  const JsonValue rejected = tool->execute(without_confirm);
  EXPECT_TRUE(called);
  ASSERT_NE(rejected.Find("code"), nullptr);
  EXPECT_EQ(rejected.Find("code")->GetString(), "confirmation_required");
  EXPECT_TRUE(rejected.Find("confirm_required")->GetBool());

  JsonValue with_confirm = without_confirm;
  with_confirm["confirm"] = JsonValue(true);
  const JsonValue accepted = tool->execute(with_confirm);
  EXPECT_EQ(accepted.Find("code"), nullptr);
  ASSERT_NE(accepted.Find("result"), nullptr);
  EXPECT_EQ(accepted.Find("result")->GetString(), "reloaded");

  with_confirm["unknown_parameter"] = JsonValue(1);
  const JsonValue invalid = tool->execute(with_confirm);
  ASSERT_NE(invalid.Find("code"), nullptr);
  EXPECT_EQ(invalid.Find("code")->GetString(), "unknown_parameter");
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
