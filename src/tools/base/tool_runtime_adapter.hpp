#ifndef GODOT_AUTOPILOT_TOOL_RUNTIME_ADAPTER_HPP
#define GODOT_AUTOPILOT_TOOL_RUNTIME_ADAPTER_HPP

#include "core/command_queue.hpp"
#include "core/control/tool_interfaces.hpp"
#include "tools/base/dispatch.hpp"
#include "tools/base/register_all.hpp"
#include "tools/base/tool_base.hpp"
#include "tools/base/tool_spec.hpp"
#include "tools/base/tool_surface.hpp"

namespace godot_autopilot {

class RegisteredToolRuntime final : public gda::control::ToolRuntime {
public:
  std::vector<gda::control::ToolDescription> descriptions() const override {
    std::vector<gda::control::ToolDescription> descriptions;
    const SurfacePtr surface = acquire_tool_surface();
    if (!surface || !surface->registry) {
      return descriptions;
    }
    for (const std::shared_ptr<ToolBase> &tool : surface->registry->all_any()) {
      gda::control::ToolDescription description;
      const ToolMeta &meta = tool->meta();
      description.name = meta.name;
      description.description = meta.description;
      description.category = meta.category;
      description.tags = meta.tags;
      description.schema = tool->input_schema().Dump();
      description.flags = tool->tool_flags();
      const auto *spec_tool = dynamic_cast<const SpecTool *>(tool.get());
      if (spec_tool != nullptr) {
        const ToolSpec &spec = spec_tool->spec();
        description.side_effect = side_effect_name(spec.side_effect);
        description.risk = description.side_effect;
        for (const ParamSpec &param : spec.params) {
          description.param_types[param.name] = param.type;
        }
        for (const ToolAlias &alias : spec.aliases) {
          description.aliases.push_back(alias.name);
        }
      }
      descriptions.push_back(std::move(description));
    }
    return descriptions;
  }

  std::vector<gda::control::CatalogEntry> catalog_entries() const override {
    const SurfacePtr surface = acquire_tool_surface();
    if (surface && surface->gcp_catalog) {
      return *surface->gcp_catalog;
    }
    std::vector<gda::control::CatalogEntry> entries;
    for (const gda::control::ToolDescription &description : descriptions()) {
      gda::control::CatalogEntry entry;
      entry.name = description.name;
      entry.description = description.description;
      entry.category = description.category;
      entry.tags = description.tags;
      entry.aliases = description.aliases;
      entry.mutating = (description.flags & tool_flags::kMutating) != 0;
      SideEffect effect = SideEffect::None;
      if (parse_side_effect(description.risk, effect)) {
        entry.high_risk = confirmation::required_for(effect);
      }
      entries.push_back(std::move(entry));
    }
    return entries;
  }

  godot_autopilot::util::JsonValue invoke(
      const std::string &name,
      const godot_autopilot::util::JsonValue &args) override {
    godot_autopilot::util::JsonValue result =
        dispatch::call_handler(name, args, dispatch::capture_depth_context());
    if (dispatch::has_deferred_marker(result)) {
      result = dispatch::resolve_deferred_wait(name, std::move(result));
    }
    return result;
  }

  void install(CommandQueue &queue, int port) override {
    install_tool_handlers(queue, port, resolve_tool_surface());
  }

  void clear() override {
    dispatch::clear_handlers();
    clear_active_registry();
  }

  const char *surface_label() const override {
    const SurfacePtr surface = acquire_tool_surface();
    return surface && surface->surface_mode == "full" ? "full" : "meta";
  }
};

} // namespace godot_autopilot

#endif
