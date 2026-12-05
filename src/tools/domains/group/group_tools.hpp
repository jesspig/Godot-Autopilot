#ifndef GODOT_AUTOPILOT_GROUP_TOOLS_HPP
#define GODOT_AUTOPILOT_GROUP_TOOLS_HPP

#include "util/json_value.hpp"
#include <memory>
#include <string>
#include <vector>

#include "tools/domains/group/group_ops.hpp"
#include <tools/base/tool_spec.hpp>
#include <tools/base/tool_lifecycle.hpp>

namespace godot_autopilot {
namespace group_tools {

namespace {

const std::vector<std::string> kNodeGroupActions = {"add", "remove"};

const std::vector<ParamSpec> kNodeGroupParams = {
    {"node_path", "string", "Path to the scene node (string, e.g. 'Enemies/Enemy1')", true},
    {"group_name", "string", "Group name to add or remove (string, e.g. 'enemies')", true},
};

inline godot_autopilot::util::JsonValue node_group_alias_args_with_action(
    const godot_autopilot::util::JsonValue &args, const char *action) {
  godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
  if (args.IsObject()) {
    out = args;
  }
  out["action"] = godot_autopilot::util::JsonValue(action);
  return out;
}

inline ToolAlias node_group_action_alias(const char *name,
                                         const char *canonical,
                                         const char *action) {
  ToolAlias alias;
  alias.name = name;
  alias.canonical = canonical;
  alias.adapt_args = [action](const godot_autopilot::util::JsonValue &args) {
    return node_group_alias_args_with_action(args, action);
  };
  alias.deprecated_since = tool_lifecycle::kDeprecatedSince;
  alias.removal_version = tool_lifecycle::kRemovalVersion;
  return alias;
}

} // namespace

inline std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> make_tools() {
  std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> v;
  v.reserve(1);
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("node_group")
      .desc("Change group membership of a scene node in the edited scene in one action tool; every action requires 'node_path' and 'group_name', is WritesScene and is registered with the editor undo/redo. action='add' adds the node to the group persistently (membership is saved with the scene) and is idempotent: an existing membership is removed first, then re-added. action='remove' removes the membership; calling it for a node not in the group is a safe no-op. The result reports 'added' or 'removed' with node_path, group and, for add, persistent=true. Use get_scene_tree(include_groups=true) to read current membership; has_group_node is a deprecated alias of that call. Deprecated aliases: add_group_node (action=add), remove_group_node (action=remove).")
      .category("Group")
      .tags({"group", "add", "remove", "add_group_node", "remove_group_node",
                "has_group_node"})
      .side_effect(SideEffect::WritesScene)
      .flags(tool_flags::kNone | tool_flags::kSceneTarget)
      .params(kNodeGroupParams)
      .handler(group_ops::handle_node_group)
      .raw_schema(schema::build_action_schema(kNodeGroupActions, kNodeGroupParams,
                                  "Group membership action: add|remove"))
      .aliases({
          node_group_action_alias("add_group_node", "node_group", "add"),
          node_group_action_alias("remove_group_node", "node_group",
                                  "remove"),
      })
      .examples({"{\"action\":\"add\",\"node_path\":\"Enemies/Enemy1\",\"group_name\":\"enemies\"}",
       "{\"action\":\"remove\",\"node_path\":\"Enemies/Enemy1\",\"group_name\":\"enemies\"}"})
      .build()));
  return v;
}

} // namespace group_tools
} // namespace godot_autopilot

#endif
