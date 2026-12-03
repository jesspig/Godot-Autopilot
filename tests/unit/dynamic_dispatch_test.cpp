#include <gtest/gtest.h>


#include <atomic>
#include <functional>
#include <mutex>
#include <string>

#include "core/command_queue.hpp"
#include "tools/base/dispatch.hpp"
#include "tools/base/dynamic_spec_store.hpp"
#include "tools/base/register_all.hpp"
#include "tools/base/runtime_ops.hpp"
#include "tools/base/tool_catalog.hpp"
#include "tools/base/tool_registry.hpp"
#include "tools/base/tool_spec.hpp"
#include "util/bm25_index.hpp"

namespace {

using godot_autopilot::ToolCatalog;
using godot_autopilot::ToolSpec;
using godot_autopilot::ToolSurfaceMode;

std::string code_of(const godot_autopilot::util::JsonValue &value) {
  const godot_autopilot::util::JsonValue *code = value.Find("code");
  return code != nullptr && code->IsString() ? code->GetString()
                                             : std::string();
}

class DynamicDispatchFixture : public ::testing::Test {
protected:
  void SetUp() override {
    queue_.drain();
    const auto registry = godot_autopilot::install_tool_handlers(
        queue_, 9540, ToolSurfaceMode::Meta);
    godot_autopilot::refresh_derived(registry, catalog_, index_);
    godot_autopilot::runtime_ops::set_editor_queue(&queue_);
    godot_autopilot::dynamic_specs::enabled().store(true);
  }

  void TearDown() override {
    {
      std::lock_guard<std::mutex> lock(godot_autopilot::dynamic_specs::mutex());
      godot_autopilot::dynamic_specs::store().clear();
    }
    godot_autopilot::dynamic_specs::enabled().store(true);
    godot_autopilot::refresh_dynamic_tools();
  godot_autopilot::refresh_derived(godot_autopilot::get_active_registry(), catalog_, index_);
    godot_autopilot::clear_active_registry();
    godot_autopilot::dispatch::clear_handlers();
    godot_autopilot::runtime_ops::set_editor_queue(nullptr);
  }

  void add_dynamic(
      const std::string &name,
      std::function<godot_autopilot::util::JsonValue(const godot_autopilot::util::JsonValue &)> handler) {
    ToolSpec spec{name, "Dynamic test tool", "Testing", {"dynamic"}};
    spec.side_effect = godot_autopilot::SideEffect::None;
    spec.flags = godot_autopilot::tool_flags::kDynamic;
    spec.handler = std::move(handler);
    std::lock_guard<std::mutex> lock(godot_autopilot::dynamic_specs::mutex());
    godot_autopilot::dynamic_specs::store().push_back(std::move(spec));
  }

  godot_autopilot::CommandQueue queue_;
  ToolCatalog catalog_;
  godot_autopilot::Bm25Index index_;
};

} // namespace


TEST_F(DynamicDispatchFixture, DynamicHandlerRecursionUsesUnifiedDispatchDepth) {
  add_dynamic("dynamic_recursive", [](const godot_autopilot::util::JsonValue &args) {
    return godot_autopilot::dispatch::call_handler(
        "dynamic_recursive", args,
        godot_autopilot::dispatch::capture_depth_context());
  });
  godot_autopilot::refresh_dynamic_tools();
  godot_autopilot::refresh_derived(godot_autopilot::get_active_registry(), catalog_, index_);

  const godot_autopilot::util::JsonValue result = godot_autopilot::dispatch::call_handler(
      "dynamic_recursive", godot_autopilot::util::JsonValue::Parse("{}"),
      godot_autopilot::dispatch::capture_depth_context());
  EXPECT_EQ(code_of(result), "depth_exceeded");
}

TEST_F(DynamicDispatchFixture, DisabledToolsDisappearAndCallsAreRejected) {
  std::atomic<int> calls{0};
  add_dynamic("toggle_tool", [&calls](const godot_autopilot::util::JsonValue &) {
    calls.fetch_add(1);
    return godot_autopilot::util::JsonValue::Parse(R"({"result":"ok"})");
  });
  godot_autopilot::refresh_dynamic_tools();
  godot_autopilot::refresh_derived(godot_autopilot::get_active_registry(), catalog_, index_);

  ASSERT_TRUE(catalog_.get_tool("toggle_tool").has_value());
  ASSERT_NE(godot_autopilot::get_active_registry()->find("toggle_tool"),
            nullptr);
  EXPECT_EQ(code_of(godot_autopilot::dispatch::call_handler(
                "toggle_tool", godot_autopilot::util::JsonValue::Parse("{}"))),
            std::string());
  EXPECT_EQ(calls.load(), 1);

  godot_autopilot::dynamic_specs::enabled().store(false);
  godot_autopilot::refresh_dynamic_tools();
  godot_autopilot::refresh_derived(godot_autopilot::get_active_registry(), catalog_, index_);

  EXPECT_FALSE(catalog_.get_tool("toggle_tool").has_value());
  EXPECT_EQ(godot_autopilot::get_active_registry()->find("toggle_tool"),
            nullptr);
  const godot_autopilot::util::JsonValue disabled = godot_autopilot::dispatch::call_handler(
      "toggle_tool", godot_autopilot::util::JsonValue::Parse("{}"));
  EXPECT_NE(disabled.Dump().find("not found"), std::string::npos);
  EXPECT_EQ(calls.load(), 1);

  godot_autopilot::dynamic_specs::enabled().store(true);
  godot_autopilot::refresh_dynamic_tools();
  godot_autopilot::refresh_derived(godot_autopilot::get_active_registry(), catalog_, index_);
  EXPECT_TRUE(catalog_.get_tool("toggle_tool").has_value());
  EXPECT_EQ(code_of(godot_autopilot::dispatch::call_handler(
                "toggle_tool", godot_autopilot::util::JsonValue::Parse("{}"))),
            std::string());
  EXPECT_EQ(calls.load(), 2);
}

TEST_F(DynamicDispatchFixture, ZeroParamDynamicToolRejectsNonObjectArguments) {
  add_dynamic("zero_param", [](const godot_autopilot::util::JsonValue &) {
    return godot_autopilot::util::JsonValue::Parse(R"({"result":"ok"})");
  });
  godot_autopilot::refresh_dynamic_tools();
  godot_autopilot::refresh_derived(godot_autopilot::get_active_registry(), catalog_, index_);

  const godot_autopilot::util::JsonValue result = godot_autopilot::dispatch::call_handler(
      "zero_param", godot_autopilot::util::JsonValue::Parse("[]"));
  EXPECT_EQ(code_of(result), "invalid_type");
}

TEST_F(DynamicDispatchFixture, InvalidDynamicDefinitionsFailClosedAtRuntime) {
  ToolSpec duplicate{"duplicate_params", "d", "Testing", {}};
  duplicate.side_effect = godot_autopilot::SideEffect::None;
  duplicate.flags = godot_autopilot::tool_flags::kDynamic;
  duplicate.params = {{"value", "string", "", false},
                      {"value", "integer", "", false}};
  duplicate.handler = [](const godot_autopilot::util::JsonValue &) {
    return godot_autopilot::util::JsonValue::Parse(R"({"result":"ok"})");
  };

  ToolSpec unsupported{"unsupported_param", "d", "Testing", {}};
  unsupported.side_effect = godot_autopilot::SideEffect::None;
  unsupported.flags = godot_autopilot::tool_flags::kDynamic;
  unsupported.params = {{"value", "unknown_kind", "", false}};
  unsupported.handler = duplicate.handler;

  {
    std::lock_guard<std::mutex> lock(godot_autopilot::dynamic_specs::mutex());
    godot_autopilot::dynamic_specs::store().push_back(std::move(duplicate));
    godot_autopilot::dynamic_specs::store().push_back(std::move(unsupported));
  }
  godot_autopilot::refresh_dynamic_tools();
  godot_autopilot::refresh_derived(godot_autopilot::get_active_registry(), catalog_, index_);

  EXPECT_EQ(code_of(godot_autopilot::dispatch::call_handler(
                "duplicate_params", godot_autopilot::util::JsonValue::Parse("{}"))),
            "invalid_tool_definition");
  EXPECT_EQ(code_of(godot_autopilot::dispatch::call_handler(
                "unsupported_param", godot_autopilot::util::JsonValue::Parse("{}"))),
            "invalid_tool_definition");
}