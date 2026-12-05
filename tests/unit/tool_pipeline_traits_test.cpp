#include "tools/base/tool_pipeline.hpp"
#include "tools/base/tool_lifecycle.hpp"
#include "tools/base/tool_spec.hpp"
#include "util/tool_image_content.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <vector>

namespace {

godot_autopilot::ToolSpec make_plain_spec() {
  godot_autopilot::ToolSpec spec;
  spec.name = "dummy_no_flags";
  spec.description = "passthrough probe";
  spec.category = "Test";
  spec.side_effect = godot_autopilot::SideEffect::None;
  spec.flags = godot_autopilot::tool_flags::kNone;
  spec.handler = [](const godot_autopilot::util::JsonValue &) {
    return godot_autopilot::util::JsonValue(godot_autopilot::util::JsonValue::object_tag);
  };
  return spec;
}

void expect_native_image(const godot_autopilot::util::JsonValue &image,
                         const std::string &data) {
  ASSERT_TRUE(image.IsObject());
  ASSERT_NE(image.Find("type"), nullptr);
  EXPECT_EQ(image.Find("type")->GetString(), "image");
  ASSERT_NE(image.Find("data"), nullptr);
  EXPECT_EQ(image.Find("data")->GetString(), data);
  ASSERT_NE(image.Find("mimeType"), nullptr);
  EXPECT_EQ(image.Find("mimeType")->GetString(), "image/png");
}

} // namespace

TEST(ToolLifecycleBuilderTest, DerivesFlagsAndRiskFromSideEffect) {
  const auto read = godot_autopilot::ToolSpec::builder()
                        .name("read_probe")
                        .desc("read only")
                        .category("Test")
                        .side_effect(godot_autopilot::SideEffect::None)
                        .flags(godot_autopilot::tool_flags::kMeta)
                        .build();
  EXPECT_EQ(read.flags, godot_autopilot::tool_flags::kMeta);
  EXPECT_EQ(read.risk, godot_autopilot::ToolRisk::kNone);

  const auto write = godot_autopilot::ToolSpec::builder()
                         .name("write_probe")
                         .desc("scene write")
                         .category("Test")
                         .side_effect(godot_autopilot::SideEffect::WritesScene)
                         .flags(godot_autopilot::tool_flags::kSceneTarget)
                         .build();
  EXPECT_NE(write.flags & godot_autopilot::tool_flags::kMutating, 0u);
  EXPECT_NE(write.flags & godot_autopilot::tool_flags::kUndoable, 0u);
  EXPECT_NE(write.flags & godot_autopilot::tool_flags::kSceneTarget, 0u);
  EXPECT_EQ(write.risk, godot_autopilot::ToolRisk::kLow);

  const auto danger = godot_autopilot::ToolSpec::builder()
                          .name("danger_probe")
                          .desc("code execution")
                          .category("Test")
                          .side_effect(godot_autopilot::SideEffect::CodeExecute)
                          .flags(godot_autopilot::tool_flags::kMeta |
                                 godot_autopilot::tool_flags::kLongBlocking)
                          .risk(godot_autopilot::ToolRisk::kHigh)
                          .build();
  EXPECT_NE(danger.flags & godot_autopilot::tool_flags::kMutating, 0u);
  EXPECT_NE(danger.flags & godot_autopilot::tool_flags::kMeta, 0u);
  EXPECT_NE(danger.flags & godot_autopilot::tool_flags::kLongBlocking, 0u);
  EXPECT_EQ(danger.risk, godot_autopilot::ToolRisk::kHigh);
}

TEST(ToolLifecycleBuilderTest, RejectsDerivedFlagsAndMismatchedRisk) {
  EXPECT_THROW(godot_autopilot::ToolSpec::builder()
                   .name("bad")
                   .desc("bad")
                   .category("Test")
                   .side_effect(godot_autopilot::SideEffect::None)
                   .flags(godot_autopilot::tool_flags::kMutating)
                   .build(),
               std::invalid_argument);
  EXPECT_THROW(godot_autopilot::ToolSpec::builder()
                   .name("bad_risk")
                   .desc("bad")
                   .category("Test")
                   .side_effect(godot_autopilot::SideEffect::None)
                   .risk(godot_autopilot::ToolRisk::kHigh)
                   .build(),
               std::invalid_argument);
}

TEST(ToolLifecycleVersionTest, ConstantsAreCentralized) {
  EXPECT_STREQ(godot_autopilot::tool_lifecycle::kDeprecatedSince, "0.4.0");
  EXPECT_STREQ(godot_autopilot::tool_lifecycle::kRemovalVersion, "0.6.0");
}

TEST(ToolPipelineTraitsTest, AttachImageDataTopLevel) {
  godot_autopilot::util::JsonValue result =
      godot_autopilot::util::JsonValue::Parse(
          R"({"data":"QUJD","format":"png","width":640,"height":480})");
  std::vector<godot_autopilot::util::JsonValue> content;
  ASSERT_TRUE(godot_autopilot::util::try_attach_image_data(result, content));
  ASSERT_EQ(content.size(), 1u);
  expect_native_image(content[0], "QUJD");
  EXPECT_EQ(result["data"].GetString(), "<attached-as-image-content>");
  ASSERT_TRUE(result["image_attached"].IsBool());
  EXPECT_TRUE(result["image_attached"].GetBool());
}

TEST(ToolPipelineTraitsTest, RejectNonPngFormat) {
  godot_autopilot::util::JsonValue result =
      godot_autopilot::util::JsonValue::Parse(R"({"data":"QUJD","format":"jpg"})");
  std::vector<godot_autopilot::util::JsonValue> content;
  std::string reason;
  EXPECT_FALSE(
      godot_autopilot::util::try_attach_image_data(result, content, &reason));
  EXPECT_TRUE(content.empty());
  EXPECT_EQ(result["data"].GetString(), "QUJD");
  EXPECT_FALSE(result.Contains("image_attached"));
  EXPECT_EQ(reason, "format is not png");
}

TEST(ToolPipelineTraitsTest, RejectMissingData) {
  godot_autopilot::util::JsonValue result =
      godot_autopilot::util::JsonValue::Parse(
          R"({"result":{"width":100,"height":50}})");
  std::vector<godot_autopilot::util::JsonValue> content;
  EXPECT_FALSE(godot_autopilot::util::try_attach_image_data(result, content));
  EXPECT_TRUE(content.empty());
  EXPECT_FALSE(result["result"].Contains("image_attached"));
}

TEST(ToolPipelineTraitsTest, RunPostWithoutFlagsPassesThrough) {
  godot_autopilot::ToolSpec spec = make_plain_spec();
  godot_autopilot::util::JsonValue args =
      godot_autopilot::util::JsonValue::Parse(R"({"observe":true})");
  godot_autopilot::util::JsonValue result =
      godot_autopilot::util::JsonValue::Parse(
          R"({"result":{"ok":true,"width":100}})");
  const std::string before = result.Dump();
  godot_autopilot::util::JsonValue out =
      godot_autopilot::pipeline::run_post(spec, args, std::move(result));
  EXPECT_EQ(out.Dump(), before);
  EXPECT_FALSE(out["result"].Contains("observe_error"));
  EXPECT_FALSE(out["result"].Contains("scene_path"));
}
