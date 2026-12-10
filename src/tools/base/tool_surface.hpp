#ifndef GODOT_AUTOPILOT_TOOL_SURFACE_HPP
#define GODOT_AUTOPILOT_TOOL_SURFACE_HPP

#include "core/control/catalog_service.hpp"
#include "tools/base/dispatch.hpp"
#include "tools/base/tool_catalog.hpp"
#include "tools/base/tool_registry.hpp"
#include "util/bm25_index.hpp"
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace godot_autopilot {

using ParamTypeView =
    std::unordered_map<std::string, std::map<std::string, std::string>>;

struct ToolSurface {
  std::shared_ptr<const ToolRegistry> registry;
  std::shared_ptr<const ToolCatalog> catalog;
  std::shared_ptr<const Bm25Index> index;
  std::shared_ptr<const dispatch::HandlerMap> handlers;
  std::shared_ptr<const dispatch::HandlerMap> meta_handlers;
  std::shared_ptr<const std::vector<gda::control::CatalogEntry>> gcp_catalog;
  std::shared_ptr<const ParamTypeView> param_types;
  int port = 0;
  std::string surface_mode = "meta";
};

using SurfacePtr = std::shared_ptr<const ToolSurface>;

SurfacePtr acquire_tool_surface();
void publish_tool_surface(SurfacePtr surface);
void clear_tool_surface();

} // namespace godot_autopilot

#endif
