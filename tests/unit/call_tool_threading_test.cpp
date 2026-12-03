#include <gtest/gtest.h>

#include <functional>
#include <mutex>
#include <string>

#include "core/command_queue.hpp"
#include "tools/base/dispatch.hpp"
#include "tools/base/job_wait.hpp"
#include "tools/base/dynamic_spec_store.hpp"
#include "tools/base/register_all.hpp"
#include "tools/base/runtime_ops.hpp"
#include "tools/base/tool_catalog.hpp"
#include "tools/base/tool_spec.hpp"
#include "util/bm25_index.hpp"
#include "util/json_value.hpp"

namespace {

using godot_autopilot::ToolCatalog;
using godot_autopilot::ToolSpec;
using godot_autopilot::ToolSurfaceMode;
using godot_autopilot::util::JsonValue;

class DirectToolThreadingFixture : public ::testing::Test {
protected:
  void SetUp() override {
    queue_.drain();
    const auto registry = godot_autopilot::install_tool_handlers(
        queue_, 9541, ToolSurfaceMode::Meta);
    godot_autopilot::refresh_derived(registry, catalog_, index_);
    godot_autopilot::runtime_ops::set_editor_queue(&queue_);
    godot_autopilot::dynamic_specs::enabled().store(true);
  }

  void TearDown() override {
    {
      std::lock_guard<std::mutex> lock(godot_autopilot::dynamic_specs::mutex());
      godot_autopilot::dynamic_specs::store().clear();
    }
    godot_autopilot::refresh_dynamic_tools();
    godot_autopilot::clear_active_registry();
    godot_autopilot::dispatch::clear_handlers();
    godot_autopilot::runtime_ops::set_editor_queue(nullptr);
  }

  void add_dynamic(const std::string &name,
                   std::function<JsonValue(const JsonValue &)> handler) {
    ToolSpec spec{name, "Deferred threading test tool", "Testing", {"dynamic"}};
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

TEST_F(DirectToolThreadingFixture, DirectToolKeepsDeferredMarkerForTransportThread) {
  add_dynamic("direct_threading_pending", [](const JsonValue &) {
    const std::string task_id =
        godot_autopilot::job_wait::start("pending", 4242, 100, std::string());
    return godot_autopilot::job_wait::mark(task_id, 4242, 100);
  });
  godot_autopilot::refresh_dynamic_tools();
  godot_autopilot::refresh_derived(godot_autopilot::get_active_registry(), catalog_, index_);

  const JsonValue args = JsonValue::Parse(
      R"({"name":"direct_threading_pending","arguments":{}})");
  const JsonValue result = godot_autopilot::dispatch::call_handler(
      "direct_threading_pending", args, godot_autopilot::dispatch::capture_depth_context());

  ASSERT_TRUE(result.IsObject());
  EXPECT_NE(result.Find("__gda_job_task"), nullptr);
  EXPECT_EQ(result.Dump().find("pending request not found"), std::string::npos);
}


