#ifndef GODOT_AUTOPILOT_REGISTER_ALL_HPP
#define GODOT_AUTOPILOT_REGISTER_ALL_HPP

#include "core/command_queue.hpp"
#include "tools/base/tool_catalog.hpp"
#include "tools/base/tool_registry.hpp"
#include "tools/base/tool_surface.hpp"
#include "util/bm25_index.hpp"
#include <chrono>
#include <memory>
#include "util/json_value.hpp"
#include <string>

namespace godot_autopilot {

enum class ToolSurfaceMode { Meta, Full };

ToolSurfaceMode resolve_tool_surface();

std::shared_ptr<ToolRegistry> install_tool_handlers(
    CommandQueue &queue, ToolCatalog &catalog, Bm25Index &index, int port,
    ToolSurfaceMode surface = ToolSurfaceMode::Meta);

std::shared_ptr<ToolRegistry> install_tool_handlers(CommandQueue &queue, int port,
    ToolSurfaceMode surface = ToolSurfaceMode::Meta);

bool tool_result_is_error(const godot_autopilot::util::JsonValue &result);

godot_autopilot::util::JsonValue tool_detail_for(const std::string &name, const SurfacePtr &surface);

godot_autopilot::util::JsonValue tool_detail_for(const std::string &name, ToolCatalog &catalog,
                               const std::shared_ptr<ToolRegistry> &registry);

void refresh_derived(const std::shared_ptr<ToolRegistry>& registry,
                     ToolCatalog& catalog, Bm25Index& index);

void refresh_dynamic_tools();

std::shared_ptr<ToolRegistry> get_active_registry();
void clear_active_registry();

} // namespace godot_autopilot

#endif
