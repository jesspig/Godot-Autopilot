#ifndef GODOT_AUTOPILOT_SCENE_PATH_HPP
#define GODOT_AUTOPILOT_SCENE_PATH_HPP

#include "error_util.hpp"

#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <string>

namespace godot_autopilot {
namespace util {

inline std::string scene_path_hint(godot::Node *scene_root) {
  if (!scene_root) {
    return "no editable scene root is currently available";
  }
  std::string root_name = to_std(scene_root->get_name());
  return "the current scene root is \"" + root_name + "\"; valid path forms: " + root_name +
         "/child path, /root/" + root_name + "/child path, child path";
}

inline void strip_leading_segment_if(std::string &path,
                                     const std::string &segment) {
  if (segment.empty())
    return;
  if (path == segment) {
    path.clear();
    return;
  }
  if (path.size() > segment.size() &&
      path.compare(0, segment.size(), segment) == 0 &&
      path[segment.size()] == '/') {
    path = path.substr(segment.size() + 1);
  }
}

inline godot::Node *resolve_scene_node(const std::string &path_str,
                                       godot::Node *scene_root,
                                       std::string *out_hint = nullptr) {
  if (!scene_root) {
    if (out_hint)
      *out_hint = scene_path_hint(nullptr);
    return nullptr;
  }
  std::string clean = path_str;
  if (!clean.empty() && clean[0] == '/') {
    clean = clean.substr(1);
  }
  strip_leading_segment_if(clean, "root");
  std::string root_name = to_std(scene_root->get_name());
  strip_leading_segment_if(clean, root_name);
  if (clean.empty() || clean == root_name) {
    return scene_root;
  }
  godot::Node *node = scene_root->get_node_or_null(
      godot::NodePath(godot::String(clean.c_str())));
  if (node) {
    if (node == scene_root) {
      return node;
    }
    godot::Node *parent = node->get_parent();
    while (parent) {
      if (parent == scene_root)
        return node;
      parent = parent->get_parent();
    }
  }
  if (out_hint)
    *out_hint = scene_path_hint(scene_root);
  return nullptr;
}

struct EditedSceneInfo {
  bool has_scene = false;
  std::string scene_path;
  bool unsaved = true;
};

inline EditedSceneInfo edited_scene_info() {
  EditedSceneInfo info;
  auto *editor = godot::EditorInterface::get_singleton();
  godot::Node *root = editor ? editor->get_edited_scene_root() : nullptr;
  if (!root)
    return info;
  info.has_scene = true;
  const godot::String scene_file_path = root->get_scene_file_path();
  info.scene_path = to_std(scene_file_path);
  if (scene_file_path.is_empty()) {
    info.unsaved = true;
    return info;
  }
  info.unsaved = editor->get_unsaved_scenes().has(scene_file_path);
  return info;
}

inline void add_scene_info_fields(godot_autopilot::util::JsonValue &target,
                                  const EditedSceneInfo &info) {
  target["scene_path"] = godot_autopilot::util::JsonValue(info.scene_path);
  target["scene_unsaved"] = godot_autopilot::util::JsonValue(info.unsaved);
  target["disk_persisted"] = godot_autopilot::util::JsonValue(false);
}

} // namespace util
} // namespace godot_autopilot

#endif
