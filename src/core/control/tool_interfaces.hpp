#ifndef GODOT_AUTOPILOT_TOOL_INTERFACES_HPP
#define GODOT_AUTOPILOT_TOOL_INTERFACES_HPP

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/control/catalog_service.hpp"
#include "util/json_value.hpp"

namespace godot_autopilot {
class CommandQueue;
}

namespace gda {
namespace control {

struct ToolDescription {
  std::string name;
  std::string schema;
  std::map<std::string, std::string> param_types;
  std::string side_effect;
  std::string risk;
  std::uint32_t flags = 0;
  std::string description;
  std::string category;
  std::vector<std::string> tags;
  std::vector<std::string> aliases;
};

class ToolDirectory {
public:
  virtual ~ToolDirectory() = default;
  virtual std::vector<ToolDescription> descriptions() const = 0;
  virtual std::vector<CatalogEntry> catalog_entries() const = 0;
};

inline std::map<std::string, std::string> param_types_of(const ToolDescription &description) {
  return description.param_types;
}

inline bool tool_invocation_failed(const godot_autopilot::util::JsonValue &result) {
  const godot_autopilot::util::JsonValue *error = result.Find("error");
  if (error != nullptr && !error->IsNull()) {
    return true;
  }
  const godot_autopilot::util::JsonValue *ok = result.Find("ok");
  return ok != nullptr && ok->IsBool() && !ok->GetBool();
}

class ToolInvoker {
public:
  virtual ~ToolInvoker() = default;
  virtual godot_autopilot::util::JsonValue invoke(const std::string &name,
                                                  const godot_autopilot::util::JsonValue &args) = 0;
};

class ToolRuntimeSetup {
public:
  virtual ~ToolRuntimeSetup() = default;
  virtual void install(godot_autopilot::CommandQueue &queue, int port) = 0;
  virtual void clear() = 0;
  virtual const char *surface_label() const = 0;
};

class ToolRuntime : public ToolDirectory, public ToolInvoker, public ToolRuntimeSetup {};

} // namespace control
} // namespace gda

#endif
