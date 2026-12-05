#include "tools/base/tool_spec.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>

namespace {

using JV = godot_autopilot::util::JsonValue;
using godot_autopilot::ToolSpec;
using godot_autopilot::make_spec_tool;
namespace tool_flags = godot_autopilot::tool_flags;
using godot_autopilot::SideEffect;

std::unique_ptr<godot_autopilot::ToolBase> make_tool(int &calls) {
  return make_spec_tool(
      ToolSpec::builder()
          .name("args_validation_probe")
          .desc("probe")
          .category("Testing")
          .side_effect(SideEffect::None)
          .params({{"path", "string", "", true},
                   {"count", "integer", "", false},
                   {"mode", "string", "", false}})
          .raw_schema(godot_autopilot::schema::build_schema(
              {{"path", "string", "", true},
               {"count", "integer", "", false},
               {"mode", "string", "", false}}))
          .handler([&calls](const JV &) {
            ++calls;
            return JV(JV::object_tag);
          })
          .build());
}

int code_number(const JV &result) {
  const godot_autopilot::util::ToolOutcome outcome =
      godot_autopilot::util::ToolOutcome::from_json(result);
  return godot_autopilot::util::error_code_numeric(outcome.code);
}

} // namespace

TEST(ToolArgsFrameworkTest, MissingRequiredRejectedBeforeHandler) {
  int calls = 0;
  std::unique_ptr<godot_autopilot::ToolBase> tool = make_tool(calls);
  const JV result = tool->execute(JV::Parse("{}"));
  EXPECT_EQ(calls, 0);
  EXPECT_EQ(code_number(result), 17);
  EXPECT_NE(std::string(result.Find("error")->GetString()).find("path"),
            std::string::npos);
}

TEST(ToolArgsFrameworkTest, WrongTypeRejectedBeforeHandler) {
  int calls = 0;
  std::unique_ptr<godot_autopilot::ToolBase> tool = make_tool(calls);
  const JV result = tool->execute(JV::Parse(R"({"path": 7})"));
  EXPECT_EQ(calls, 0);
  EXPECT_EQ(code_number(result), 18);
}

TEST(ToolArgsFrameworkTest, UnknownParameterRejectedBeforeHandler) {
  int calls = 0;
  std::unique_ptr<godot_autopilot::ToolBase> tool = make_tool(calls);
  const JV result = tool->execute(JV::Parse(R"({"path": "x", "extra": 1})"));
  EXPECT_EQ(calls, 0);
  EXPECT_EQ(code_number(result), 19);
  EXPECT_NE(std::string(result.Find("error")->GetString()).find("extra"),
            std::string::npos);
}

TEST(ToolArgsFrameworkTest, ConfirmAndMetaAreWhitelisted) {
  int calls = 0;
  std::unique_ptr<godot_autopilot::ToolBase> tool = make_tool(calls);
  const JV result = tool->execute(
      JV::Parse(R"({"path": "x", "confirm": true, "_meta": {"a": 1}})"));
  EXPECT_EQ(calls, 1);
  EXPECT_EQ(result.Find("error"), nullptr);
}

TEST(ToolArgsFrameworkTest, EnumFromSchemaIsValidated) {
  int calls = 0;
  JV schema = godot_autopilot::schema::build_schema(
      {{"mode", "string", "", false}});
  JV values(JV::array_tag);
  values.PushBack(JV("a"));
  values.PushBack(JV("b"));
  (*schema.Find("properties"))["mode"]["enum"] = std::move(values);
  auto tool = make_spec_tool(ToolSpec::builder()
                                 .name("args_enum_probe")
                                 .desc("probe")
                                 .side_effect(SideEffect::None)
                                 .params({{"mode", "string", "", false}})
                                 .raw_schema(schema)
                                 .handler([&calls](const JV &) {
                                   ++calls;
                                   return JV(JV::object_tag);
                                 })
                                 .build());
  EXPECT_EQ(code_number(tool->execute(JV::Parse(R"({"mode": "a"})"))), 0);
  EXPECT_EQ(code_number(tool->execute(JV::Parse(R"({"mode": "c"})"))), 18);
  EXPECT_EQ(calls, 1);
}

TEST(ToolArgsFrameworkTest, DynamicToolsUseSameValidationPath) {
  int calls = 0;
  auto tool = make_spec_tool(ToolSpec::builder()
                                 .name("args_dynamic_probe")
                                 .desc("probe")
                                 .flags(tool_flags::kDynamic)
                                 .params({{"value", "integer", "", true}})
                                 .handler([&calls](const JV &) {
                                   ++calls;
                                   return JV(JV::object_tag);
                                 })
                                 .build());
  EXPECT_EQ(code_number(tool->execute(JV::Parse("{}"))), 17);
  EXPECT_EQ(code_number(tool->execute(JV::Parse(R"({"value":"x"})"))), 18);
  EXPECT_EQ(code_number(tool->execute(JV::Parse(R"({"value":1,"junk":2})"))), 19);
  EXPECT_EQ(calls, 0);
  EXPECT_EQ(code_number(tool->execute(JV::Parse(R"({"value":1})"))), 0);
  EXPECT_EQ(calls, 1);
}