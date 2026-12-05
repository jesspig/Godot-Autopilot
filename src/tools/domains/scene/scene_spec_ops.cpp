#include "tools/domains/scene/scene_spec_ops.hpp"
#include "tools/base/tool_invoke.hpp"
#include "util/scene_path.hpp"
#include "core/observability/log_system.hpp"
#include "core/editor_readiness.hpp"
#include "core/scene_dirty_tracker.hpp"
#include "tools/domains/property/property_ops.hpp"
#include "tools/domains/resource/resource_ops.hpp"
#include "util/error_util.hpp"
#include "util/inline_resource_json.hpp"
#include "util/type_hint.hpp"
#include "util/variant_json.hpp"
#include <godot_cpp/core/object.hpp>
#include <algorithm>
#include <exception>
#include <string>
#include <vector>
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/memory.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/typed_array.hpp>

namespace godot_autopilot {
namespace scene_spec_ops {

namespace {

bool spec_name_is_valid(const std::string &name) {
  return !name.empty() && name.find('/') == std::string::npos &&
         name.find(':') == std::string::npos;
}

godot_autopilot::util::JsonValue spec_error(const std::string &msg) {
  godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
  e["error"] = godot_autopilot::util::JsonValue(msg);
  return e;
}

std::string spec_relative_path(godot::Node *node, godot::Node *scene_root) {
  if (!node)
    return "";
  if (!scene_root)
    return util::to_std(node->get_name());
  std::string abs_path = util::to_std(node->get_path());
  std::string root_pref = util::to_std(scene_root->get_path());
  if (abs_path == root_pref)
    return util::to_std(node->get_name());
  if (abs_path.find(root_pref + "/") == 0)
    return abs_path.substr(root_pref.size() + 1);
  return abs_path;
}

bool spec_prop_is_object_typed(const godot::Node *node,
                               const std::string &prop_name,
                               const godot_autopilot::util::JsonValue &raw_value) {
  godot::TypedArray<godot::Dictionary> props = node->get_property_list();
  for (int64_t i = 0; i < props.size(); i++) {
    godot::Dictionary dict = props[i];
    if (!dict.has("name") || !dict.has("type"))
      continue;
    if (util::to_std(dict["name"].operator godot::String()) != prop_name)
      continue;
    return static_cast<godot::Variant::Type>(static_cast<int>(dict["type"])) ==
           godot::Variant::OBJECT;
  }
  if (raw_value.IsString()) {
    const std::string str = raw_value.GetString();
    return str.rfind("res://", 0) == 0 || str.rfind("memory://", 0) == 0;
  }
  if (raw_value.IsObject()) {
    const godot_autopilot::util::JsonValue *ref = raw_value.Find("path");
    if (!ref)
      ref = raw_value.Find("resource");
    return ref != nullptr && ref->IsString();
  }
  return false;
}

void spec_read_node_fields(const godot_autopilot::util::JsonValue &spec, std::string &type,
                           std::string &name) {
  type = "Node";
  if (auto *t = spec.Find("type"); t && t->IsString() && !t->GetString().empty())
    type = t->GetString();
  name = "Node";
  if (auto *n = spec.Find("name"); n && n->IsString() && !n->GetString().empty())
    name = n->GetString();
}

bool spec_validate_node(const godot_autopilot::util::JsonValue &spec, int depth, int &count,
                        int &max_depth_seen, const std::string &loc,
                        godot::ClassDBSingleton *cdbs, std::string &error) {
  if (depth > SPEC_MAX_DEPTH) {
    error = "spec recursion depth exceeds the limit " + std::to_string(SPEC_MAX_DEPTH) +
            " (at " + loc + ")";
    return false;
  }
  if (!spec.IsObject()) {
    error = "spec node must be an object (at " + loc + ")";
    return false;
  }
  if (++count > SPEC_MAX_NODES) {
    error = "spec node count exceeds the limit " + std::to_string(SPEC_MAX_NODES) +
            " (at " + loc + ")";
    return false;
  }
  if (depth > max_depth_seen)
    max_depth_seen = depth;

  std::string type, name;
  spec_read_node_fields(spec, type, name);
  if (auto *t = spec.Find("type");
      t && (!t->IsString() || t->GetString().empty())) {
    error = "spec.type must be a non-empty string (at " + loc + ")";
    return false;
  }
  if (auto *n = spec.Find("name"); n && !n->IsString()) {
    error = "spec.name must be a string (at " + loc + ")";
    return false;
  }
  if (!spec_name_is_valid(name)) {
    error = "spec.name '" + name + "' is invalid (at " + loc +
            "): '/' and ':' are not allowed in node names";
    return false;
  }
  if (!cdbs) {
    error = "ClassDB singleton unavailable";
    return false;
  }
  if (!cdbs->is_parent_class(godot::StringName(type.c_str()),
                             godot::StringName("Node"))) {
    error = type + " is not a Node subclass (at " + loc + ")";
    return false;
  }
  if (auto *props = spec.Find("props");
      props && !props->IsObject()) {
    error = "spec.props must be an object (at " + loc + ")";
    return false;
  }
  auto *children = spec.Find("children");
  if (!children)
    return true;
  if (!children->IsArray()) {
    error = "spec.children must be an array (at " + loc + ")";
    return false;
  }
  const auto &arr = children->GetArray();
  for (size_t i = 0; i < arr.size(); i++) {
    if (!spec_validate_node(arr[i], depth + 1, count, max_depth_seen,
                            loc + ".children[" + std::to_string(i) + "]", cdbs,
                            error))
      return false;
  }
  return true;
}

void spec_collect_preview(const godot_autopilot::util::JsonValue &spec, const std::string &parent_rel,
                          godot_autopilot::util::JsonValue &out) {
  std::string type, name;
  spec_read_node_fields(spec, type, name);
  std::string rel = parent_rel.empty() ? name : parent_rel + "/" + name;
  godot_autopilot::util::JsonValue item(godot_autopilot::util::JsonValue::object_tag);
  item["path"] = godot_autopilot::util::JsonValue(rel);
  item["type"] = godot_autopilot::util::JsonValue(type);
  item["name"] = godot_autopilot::util::JsonValue(name);
  int64_t prop_count = 0;
  if (auto *props = spec.Find("props"); props && props->IsObject())
    prop_count = static_cast<int64_t>(props->GetObject().size());
  item["property_count"] = godot_autopilot::util::JsonValue(prop_count);
  out.PushBack(std::move(item));
  if (auto *children = spec.Find("children");
      children && children->IsArray()) {
    for (const auto &child : children->GetArray())
      spec_collect_preview(child, rel, out);
  }
}

bool spec_apply_props(godot::Node *node, const godot_autopilot::util::JsonValue &props,
                      const std::string &node_rel, const std::string &loc,
                      int64_t &applied_count,
                      std::vector<godot_autopilot::util::JsonValue> &warnings, std::string &error) {
  std::vector<std::string> object_props;
  for (const auto &kv : props) {
    if (spec_prop_is_object_typed(node, kv.first, kv.second))
      object_props.push_back(kv.first);
  }
  for (int pass = 0; pass < 2; pass++) {
    for (const auto &kv : props) {
      const bool object_typed =
          std::find(object_props.begin(), object_props.end(), kv.first) !=
          object_props.end();
      if (object_typed != (pass == 0))
        continue;
      godot_autopilot::util::JsonValue prop_args(godot_autopilot::util::JsonValue::object_tag);
      prop_args["path"] = godot_autopilot::util::JsonValue(node_rel);
      prop_args["property"] = godot_autopilot::util::JsonValue(kv.first);
      prop_args["value"] = kv.second;
      godot_autopilot::util::JsonValue prop_result;
      try {
        prop_result = godot_autopilot::property_ops::handle_set(prop_args);
      } catch (const std::exception &e) {
        error = "applying property '" + kv.first + "' (at " + loc +
                "]: exception: " + e.what();
        return false;
      } catch (...) {
        error = "applying property '" + kv.first + "' (at " + loc + "): unknown exception";
        return false;
      }
      if (auto *err = prop_result.Find("error")) {
        error = "applying property '" + kv.first + "' (at " + loc +
                "] failed: " + err->GetString();
        return false;
      }
      if (auto *warn = prop_result.Find("warning");
          warn && warn->IsString()) {
        godot_autopilot::util::JsonValue w(godot_autopilot::util::JsonValue::object_tag);
        w["path"] = godot_autopilot::util::JsonValue(node_rel);
        w["property"] = godot_autopilot::util::JsonValue(kv.first);
        w["warning"] = godot_autopilot::util::JsonValue(warn->GetString());
        warnings.push_back(std::move(w));
      }
      applied_count++;
    }
  }
  return true;
}

bool spec_build_node(const godot_autopilot::util::JsonValue &spec, godot::Node *parent,
                     godot::Node *scene_root, const std::string &loc,
                     godot::ClassDBSingleton *cdbs,
                     std::vector<godot_autopilot::util::JsonValue> &created,
                     std::vector<godot_autopilot::util::JsonValue> &warnings,
                     int64_t &applied_count, std::string &error) {
  std::string type, name;
  spec_read_node_fields(spec, type, name);

  godot::Variant obj_var = cdbs->instantiate(godot::StringName(type.c_str()));
  if (obj_var.get_type() == godot::Variant::NIL) {
    error = "failed to instantiate node type: " + type + " (at " + loc + ")";
    return false;
  }
  auto *node = godot::Object::cast_to<godot::Node>(obj_var);
  if (!node) {
    error = "instantiated result is not a Node: " + type + " (at " + loc + ")";
    return false;
  }
  node->set_name(godot::StringName(name.c_str()));
  parent->add_child(node);
  if (node != scene_root)
    node->set_owner(scene_root);

  std::string node_rel = spec_relative_path(node, scene_root);
  godot_autopilot::util::JsonValue created_item(godot_autopilot::util::JsonValue::object_tag);
  created_item["path"] = godot_autopilot::util::JsonValue(node_rel);
  created_item["type"] = godot_autopilot::util::JsonValue(util::to_std(node->get_class()));
  created.push_back(std::move(created_item));

  if (auto *props = spec.Find("props"); props && props->IsObject()) {
    if (!spec_apply_props(node, *props, node_rel, loc, applied_count, warnings,
                          error))
      return false;
  }
  if (auto *children = spec.Find("children");
      children && children->IsArray()) {
    const auto &arr = children->GetArray();
    for (size_t i = 0; i < arr.size(); i++) {
      if (!spec_build_node(arr[i], node, scene_root,
                           loc + ".children[" + std::to_string(i) + "]", cdbs,
                           created, warnings, applied_count, error))
        return false;
    }
  }
  return true;
}

void spec_free_subtree(godot::Node *top) {
  if (!top)
    return;
  auto children = top->get_children();
  for (int i = static_cast<int>(children.size()) - 1; i >= 0; --i) {
    if (auto *child = godot::Object::cast_to<godot::Node>(children[i])) {
      top->remove_child(child);
      spec_free_subtree(child);
    }
  }
  memdelete(top);
}

void spec_rollback_subtree(godot::Node *top) {
  if (!top)
    return;
  if (godot::Node *parent = top->get_parent())
    parent->remove_child(top);
  spec_free_subtree(top);
}

bool spec_trial_find_property(godot::Node *node, const std::string &prop_name,
                              godot::Dictionary &out_info) {
  godot::TypedArray<godot::Dictionary> props = node->get_property_list();
  for (int64_t i = 0; i < props.size(); i++) {
    godot::Dictionary dict = props[i];
    if (!dict.has("name"))
      continue;
    if (util::to_std(dict["name"].operator godot::String()) != prop_name)
      continue;
    out_info = dict;
    return true;
  }
  return false;
}

bool spec_trial_value(const godot::Dictionary &info,
                      const std::string &prop_name,
                      const godot_autopilot::util::JsonValue &raw_value, const std::string &loc,
                      std::string &error) {
  godot::Variant::Type value_type = godot::Variant::NIL;
  if (info.has("type"))
    value_type =
        static_cast<godot::Variant::Type>(static_cast<int>(info["type"]));
  const bool object_typed = value_type == godot::Variant::OBJECT;
  if (value_type == godot::Variant::NODE_PATH) {
    if (!raw_value.IsString()) {
      error = "applying property '" + prop_name + "' (at " + loc +
              "] failed: node path property requires a string value";
      return false;
    }
    return true;
  }
  if (object_typed && raw_value.IsString()) {
    const std::string s = raw_value.GetString();
    if (s.rfind("res://", 0) != 0 && s.rfind("memory://", 0) != 0)
      return true;
  }
  if (object_typed && raw_value.IsObject()) {
    godot::Variant tmp;
    std::string resource_error;
    if (resource_ops::try_resolve_resource_value(raw_value, tmp,
                                                 resource_error)) {
      if (!resource_error.empty()) {
        error = "applying property '" + prop_name + "' (at " + loc +
                "] failed: " + resource_error;
        return false;
      }
      return true;
    }
    if (util::inline_resource::inspect(raw_value).shape !=
        util::inline_resource::Shape::not_inline) {
      property_ops::InlineResourceBuild inline_build;
      try {
        inline_build = property_ops::build_inline_resource_value(
            info, raw_value, prop_name, loc, 1);
      } catch (const std::exception &e) {
        error = "applying property '" + prop_name + "' (at " + loc +
                "]: exception: " + e.what();
        return false;
      } catch (...) {
        error = "applying property '" + prop_name + "' (at " + loc +
                "]: exception: unknown exception";
        return false;
      }
      if (inline_build.has_error) {
        const godot_autopilot::util::JsonValue *detail = inline_build.error.Find("error");
        error = "applying property '" + prop_name + "' (at " + loc + "] failed: " +
                (detail && detail->IsString()
                     ? detail->GetString()
                     : std::string("inline resource build failed"));
        return false;
      }
    }
    return true;
  }
  if (value_type == godot::Variant::ARRAY) {
    if (!raw_value.IsArray()) {
      error = "applying property '" + prop_name + "' (at " + loc +
              "] failed: refusing to write (a non-array value would silently "
              "clear the array)";
      return false;
    }
    for (const auto &element : raw_value.GetArray()) {
      bool resource_shaped = false;
      if (element.IsString()) {
        const std::string s = element.GetString();
        resource_shaped =
            s.rfind("res://", 0) == 0 || s.rfind("memory://", 0) == 0;
      } else if (element.IsObject()) {
        const godot_autopilot::util::JsonValue *ref = element.Find("path");
        if (!ref)
          ref = element.Find("resource");
        resource_shaped = ref != nullptr && ref->IsString();
      }
      if (!resource_shaped)
        continue;
      godot::Variant tmp;
      std::string resource_error;
      if (resource_ops::try_resolve_resource_value(element, tmp,
                                                   resource_error) &&
          !resource_error.empty()) {
        error = "applying property '" + prop_name + "' (at " + loc +
                "] failed: " + resource_error;
        return false;
      }
    }
    return true;
  }
  godot::Variant converted;
  std::string resource_error;
  if (resource_ops::try_resolve_resource_value(raw_value, converted,
                                               resource_error)) {
    if (!resource_error.empty()) {
      error = "applying property '" + prop_name + "' (at " + loc +
              "] failed: " + resource_error;
      return false;
    }
    return true;
  }
  try {
    VariantJson::deserialize_strict(
        raw_value, util::infer_type_hint(info, std::string()));
  } catch (const std::exception &e) {
    error = "applying property '" + prop_name + "' (at " + loc +
            "] failed: cannot convert value: " + e.what();
    return false;
  } catch (...) {
    error = "applying property '" + prop_name + "' (at " + loc +
            "] failed: cannot convert value";
    return false;
  }
  return true;
}

bool spec_trial_props(godot::Node *node, const godot_autopilot::util::JsonValue &props,
                      const std::string &loc, int64_t &checked_count,
                      std::string &error) {
  for (const auto &kv : props) {
    godot::Dictionary info;
    if (!spec_trial_find_property(node, kv.first, info)) {
      if (kv.first.find('.') == std::string::npos && kv.second.IsObject() &&
          !kv.second.GetObject().empty()) {
        std::vector<std::string> family =
            property_ops::find_property_family(node, kv.first);
        if (!family.empty()) {
          for (const auto &sub : kv.second.GetObject()) {
            std::string name = kv.first + "/" + sub.first;
            godot::Dictionary sub_info;
            if (!spec_trial_find_property(node, name, sub_info)) {
              std::string available;
              for (size_t i = 0; i < family.size(); i++) {
                if (i > 0)
                  available += ", ";
                available +=
                    "'" + family[i].substr(kv.first.size() + 1) + "'";
              }
              error = "applying property '" + kv.first + "' (at " + loc +
                      "] failed: property '" + kv.first +
                      "' is a property family and must be expanded per item; "
                      "item '" +
                      sub.first +
                      "' is not a valid family item; available items: " +
                      available;
              return false;
            }
            if (!spec_trial_value(sub_info, name, sub.second, loc, error))
              return false;
          }
          checked_count++;
          continue;
        }
      }
      error = "applying property '" + kv.first + "' (at " + loc +
              "] failed: property '" + kv.first + "' does not exist on " +
              util::to_std(node->get_class());
      return false;
    }
    if (!spec_trial_value(info, kv.first, kv.second, loc, error))
      return false;
    checked_count++;
  }
  return true;
}

bool spec_trial_node(const godot_autopilot::util::JsonValue &spec,
                     godot::ClassDBSingleton *cdbs, const std::string &loc,
                     int64_t &node_count, int64_t &prop_count,
                     std::string &error) {
  std::string type, name;
  spec_read_node_fields(spec, type, name);
  godot::Variant obj_var =
      cdbs->instantiate(godot::StringName(type.c_str()));
  godot::Node *node = godot::Object::cast_to<godot::Node>(obj_var);
  if (!node) {
    error = "failed to instantiate node type: " + type + " (at " + loc + ")";
    return false;
  }
  node_count++;
  bool ok = true;
  if (auto *props = spec.Find("props"); props && props->IsObject())
    ok = spec_trial_props(node, *props, loc, prop_count, error);
  if (ok) {
    if (auto *children = spec.Find("children");
        children && children->IsArray()) {
      const auto &arr = children->GetArray();
      for (size_t i = 0; i < arr.size() && ok; i++) {
        ok = spec_trial_node(arr[i], cdbs,
                             loc + ".children[" + std::to_string(i) + "]",
                             node_count, prop_count, error);
      }
    }
  }
  memdelete(node);
  return ok;
}

bool spec_build_top_item(const godot_autopilot::util::JsonValue &spec, godot::Node *parent,
                         bool as_root, godot::EditorInterface *editor,
                         godot::Node *&scene_root,
                         godot::ClassDBSingleton *cdbs, const std::string &loc,
                         std::vector<godot_autopilot::util::JsonValue> &created,
                         std::vector<godot_autopilot::util::JsonValue> &warnings,
                         int64_t &applied_count, std::string &error,
                         godot::Node *&out_top) {
  out_top = nullptr;
  std::string type, top_name;
  spec_read_node_fields(spec, type, top_name);
  godot::Node *top = nullptr;
  try {
    godot::Variant obj_var =
        cdbs->instantiate(godot::StringName(type.c_str()));
    top = godot::Object::cast_to<godot::Node>(obj_var);
    if (!top) {
      error = "failed to instantiate node type: " + type + " (at " + loc + ")";
      return false;
    }
    top->set_name(godot::StringName(top_name.c_str()));
    if (as_root) {
      editor->add_root_node(top);
      scene_root = editor->get_edited_scene_root();
    } else {
      if (!parent) {
        error = "scene root unavailable; cannot determine owner for the new node";
        spec_free_subtree(top);
        return false;
      }
      parent->add_child(top);
    }
    if (!scene_root) {
      error = "scene root unavailable; cannot determine owner for the new node";
      spec_rollback_subtree(top);
      top = nullptr;
      return false;
    }
    if (top != scene_root)
      top->set_owner(scene_root);
    std::string top_rel = spec_relative_path(top, scene_root);
    godot_autopilot::util::JsonValue created_item(godot_autopilot::util::JsonValue::object_tag);
    created_item["path"] = godot_autopilot::util::JsonValue(top_rel);
    created_item["type"] = godot_autopilot::util::JsonValue(util::to_std(top->get_class()));
    created.push_back(std::move(created_item));
    if (auto *props = spec.Find("props"); props && props->IsObject()) {
      if (!spec_apply_props(top, *props, top_rel, loc, applied_count, warnings,
                            error)) {
        spec_rollback_subtree(top);
        top = nullptr;
        return false;
      }
    }
    if (auto *children = spec.Find("children");
        children && children->IsArray()) {
      const auto &arr = children->GetArray();
      for (size_t i = 0; i < arr.size(); i++) {
        if (!spec_build_node(arr[i], top, scene_root,
                             loc + ".children[" + std::to_string(i) + "]",
                             cdbs, created, warnings, applied_count, error)) {
          spec_rollback_subtree(top);
          top = nullptr;
          return false;
        }
      }
    }
  } catch (const std::exception &e) {
    error = std::string("exception while building subtree: ") + e.what();
    if (top) {
      spec_rollback_subtree(top);
      top = nullptr;
    }
    return false;
  } catch (...) {
    error = "unknown exception while building subtree";
    if (top) {
      spec_rollback_subtree(top);
      top = nullptr;
    }
    return false;
  }
  out_top = top;
  return true;
}

} // namespace

godot_autopilot::util::JsonValue handle_build_from_spec(const godot_autopilot::util::JsonValue &args) {
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "build_nodes_from_spec called");

  auto *spec_arg = args.Find("spec");
  if (!spec_arg)
    return spec_error("missing required parameter: spec (object or array of "
                      "sibling objects)");
  std::vector<const godot_autopilot::util::JsonValue *> top_specs;
  std::vector<std::string> top_locs;
  if (spec_arg->IsObject()) {
    top_specs.push_back(spec_arg);
    top_locs.emplace_back("spec");
  } else if (spec_arg->IsArray()) {
    const auto &arr = spec_arg->GetArray();
    if (arr.empty())
      return spec_error("parameter 'spec' array must not be empty");
    for (size_t i = 0; i < arr.size(); i++) {
      if (!arr[i].IsObject())
        return spec_error("spec[" + std::to_string(i) + "] must be an object");
      top_specs.push_back(&arr[i]);
      top_locs.push_back("spec[" + std::to_string(i) + "]");
    }
  } else {
    return spec_error("missing required parameter: spec (object or array of "
                      "sibling objects)");
  }

  std::string parent_path;
  if (auto *pp = args.Find("parent_path")) {
    if (!pp->IsString())
      return spec_error("parameter 'parent_path' must be a string");
    parent_path = pp->GetString();
  }
  bool dry_run = false;
  for (const char *flag : {"dry_run", "preview"}) {
    if (auto *f = args.Find(flag)) {
      if (!f->IsBool())
        return spec_error(std::string("parameter '") + flag +
                          "' must be a boolean");
      dry_run = dry_run || f->GetBool();
    }
  }

  auto *cdbs = godot::ClassDBSingleton::get_singleton();
  int count = 0;
  int max_depth_seen = 0;
  std::string validation_error;
  for (size_t t = 0; t < top_specs.size(); t++) {
    if (!spec_validate_node(*top_specs[t], 0, count, max_depth_seen,
                            top_locs[t], cdbs, validation_error)) {
      godot_autopilot::util::JsonValue e = spec_error(validation_error);
      e["rolled_back"] = godot_autopilot::util::JsonValue(false);
      return e;
    }
  }

  auto *editor = godot::EditorInterface::get_singleton();
  if (!editor)
    return spec_error("EditorInterface not available");
  godot::Node *scene_root = editor->get_edited_scene_root();
  const util::EditedSceneInfo scene_info = util::edited_scene_info();

  if (dry_run) {
    godot_autopilot::util::JsonValue nodes(godot_autopilot::util::JsonValue::array_tag);
    for (size_t t = 0; t < top_specs.size(); t++)
      spec_collect_preview(*top_specs[t], parent_path, nodes);
    int64_t trial_nodes = 0;
    int64_t trial_props = 0;
    std::string trial_error;
    for (size_t t = 0; t < top_specs.size() && trial_error.empty(); t++) {
      spec_trial_node(*top_specs[t], cdbs, top_locs[t], trial_nodes,
                      trial_props, trial_error);
    }
    if (!trial_error.empty()) {
      godot_autopilot::util::JsonValue e = spec_error(trial_error);
      e["rolled_back"] = godot_autopilot::util::JsonValue(false);
      return e;
    }
    godot_autopilot::util::JsonValue inner(godot_autopilot::util::JsonValue::object_tag);
    inner["mode"] = godot_autopilot::util::JsonValue("dry_run");
    inner["node_count"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(count));
    inner["max_depth"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(max_depth_seen));
    inner["parent_path"] = godot_autopilot::util::JsonValue(parent_path);
    inner["nodes"] = std::move(nodes);
    inner["trial_node_count"] = godot_autopilot::util::JsonValue(trial_nodes);
    inner["trial_property_count"] = godot_autopilot::util::JsonValue(trial_props);
    inner["writable"] = godot_autopilot::util::JsonValue(true);
    inner["note"] = godot_autopilot::util::JsonValue(
        "dry_run performed a real conversion trial for every property and all passed; nothing was written to the scene, writing is safe; "
        "sibling name collisions are renamed automatically by the engine; use paths in the built response");
    util::add_scene_info_fields(inner, scene_info);
    godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
    r["result"] = std::move(inner);
    util::add_scene_info_fields(r, scene_info);
    return r;
  }

  godot::Node *parent = nullptr;
  bool top_becomes_root = false;
  if (parent_path.empty()) {
    if (scene_root) {
      parent = scene_root;
    } else {
      top_becomes_root = true;
    }
  } else {
    std::string hint;
    parent = godot_autopilot::util::resolve_scene_node(parent_path, scene_root,
                                                       &hint);
    if (!parent) {
      godot_autopilot::util::JsonValue e = spec_error("parent node not found: " + parent_path +
                                    " — " + hint);
      e = startup_gated_error(editor_in_startup_window(), e);
      e["rolled_back"] = godot_autopilot::util::JsonValue(false);
      return e;
    }
  }

  std::vector<godot_autopilot::util::JsonValue> created;
  std::vector<godot_autopilot::util::JsonValue> warnings;
  std::vector<godot::Node *> built_tops;
  int64_t applied_count = 0;
  std::string build_error;
  bool built_ok = false;
  try {
    built_ok = true;
    for (size_t t = 0; t < top_specs.size(); t++) {
      const bool as_root = top_becomes_root && t == 0;
      godot::Node *attach =
          as_root ? nullptr : (top_becomes_root ? scene_root : parent);
      godot::Node *built = nullptr;
      std::string item_error;
      if (!spec_build_top_item(*top_specs[t], attach, as_root, editor,
                               scene_root, cdbs, top_locs[t], created, warnings,
                               applied_count, item_error, built)) {
        build_error = item_error;
        built_ok = false;
        break;
      }
      built_tops.push_back(built);
    }
  } catch (const std::exception &e) {
    build_error = std::string("exception while building subtree: ") + e.what();
    built_ok = false;
  } catch (...) {
    build_error = "unknown exception while building subtree";
    built_ok = false;
  }
  if (!built_ok) {
    for (godot::Node *built : built_tops)
      spec_rollback_subtree(built);
    built_tops.clear();
    godot_autopilot::util::JsonValue e = spec_error(build_error.empty()
                                      ? "subtree build failed; whole subtree rolled back"
                                      : build_error + "; whole subtree rolled back with no leftovers");
    e["rolled_back"] = godot_autopilot::util::JsonValue(true);
    LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                              "build_nodes_from_spec rolled back");
    return e;
  }

  std::string first_type, first_name;
  spec_read_node_fields(*top_specs[0], first_type, first_name);
  godot::Node *first_top = built_tops.front();
  if (scene_root) {
    godot::StringName top_sn(first_type.c_str());
    if (cdbs->is_parent_class(top_sn, godot::StringName("Node2D"))) {
      editor->set_main_screen_editor(godot::String("2D"));
    } else if (cdbs->is_parent_class(top_sn, godot::StringName("Node3D"))) {
      editor->set_main_screen_editor(godot::String("3D"));
    }
  }

  std::string result_path = spec_relative_path(first_top, scene_root);
  scene_dirty_tracker::mark_scene_modified();
  const util::EditedSceneInfo scene_info_now = util::edited_scene_info();
  godot_autopilot::util::JsonValue inner(godot_autopilot::util::JsonValue::object_tag);
  inner["mode"] = godot_autopilot::util::JsonValue("built");
  if (top_specs.size() == 1) {
    inner["path"] = godot_autopilot::util::JsonValue(result_path);
    inner["name"] = godot_autopilot::util::JsonValue(util::to_std(first_top->get_name()));
    inner["type"] = godot_autopilot::util::JsonValue(util::to_std(first_top->get_class()));
  } else {
    inner["spec_count"] =
        godot_autopilot::util::JsonValue(static_cast<int64_t>(top_specs.size()));
    godot_autopilot::util::JsonValue paths_arr(godot_autopilot::util::JsonValue::array_tag);
    for (godot::Node *built : built_tops)
      paths_arr.PushBack(
          godot_autopilot::util::JsonValue(spec_relative_path(built, scene_root)));
    inner["paths"] = std::move(paths_arr);
  }
  inner["node_count"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(created.size()));
  inner["applied_property_count"] = godot_autopilot::util::JsonValue(applied_count);
  godot_autopilot::util::JsonValue created_arr(godot_autopilot::util::JsonValue::array_tag);
  for (auto &item : created)
    created_arr.PushBack(std::move(item));
  inner["created"] = std::move(created_arr);
  if (!warnings.empty()) {
    godot_autopilot::util::JsonValue warnings_arr(godot_autopilot::util::JsonValue::array_tag);
    for (auto &w : warnings)
      warnings_arr.PushBack(std::move(w));
    inner["property_warnings"] = std::move(warnings_arr);
  }
  inner["rolled_back"] = godot_autopilot::util::JsonValue(false);
  std::string undo_text;
  if (top_specs.size() == 1 || top_becomes_root) {
    undo_text = top_becomes_root
                    ? "close scene " + result_path +
                          " without saving (close_editor_scene)"
                    : "delete node " + result_path + " (delete_scene_node)";
  } else {
    undo_text = "delete node ";
    for (size_t i = 0; i < built_tops.size(); i++) {
      if (i > 0)
        undo_text += ", ";
      undo_text += spec_relative_path(built_tops[i], scene_root);
    }
    undo_text += " (delete_scene_node)";
  }
  inner["undo"] = godot_autopilot::util::JsonValue(undo_text);
  util::add_scene_info_fields(inner, scene_info_now);
  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = std::move(inner);
  util::add_scene_info_fields(r, scene_info_now);
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "build_nodes_from_spec completed");
  return r;
}

godot_autopilot::util::JsonValue handle_spawn_bundle(const godot_autopilot::util::JsonValue &args) {
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "spawn_node_bundle called");
  std::string type = "Node";
  if (auto *t = args.Find("type")) {
    if (!t->IsString() || t->GetString().empty())
      return spec_error("parameter 'type' must be a non-empty string");
    type = t->GetString();
  }
  std::string name = "Node";
  if (auto *n = args.Find("name")) {
    if (!n->IsString())
      return spec_error("parameter 'name' must be a string");
    if (!n->GetString().empty())
      name = n->GetString();
  }
  if (!spec_name_is_valid(name))
    return spec_error("parameter 'name' '" + name +
                      "' is invalid — '/' and ':' are not allowed in node names");
  std::string parent_path;
  if (auto *pp = args.Find("parent_path")) {
    if (!pp->IsString())
      return spec_error("parameter 'parent_path' must be a string");
    parent_path = pp->GetString();
  }
  const godot_autopilot::util::JsonValue *properties = args.Find("properties");
  if (properties && !properties->IsObject())
    return spec_error("parameter 'properties' must be an object mapping "
                      "property names to values");
  std::string script_path;
  bool has_script = false;
  if (auto *sp = args.Find("script_path")) {
    if (!sp->IsString() || sp->GetString().empty())
      return spec_error("parameter 'script_path' must be a non-empty string");
    script_path = sp->GetString();
    if (script_path.rfind("res://", 0) != 0)
      return spec_error("parameter 'script_path' must start with 'res://'");
    has_script = true;
  }
  std::vector<std::string> groups;
  if (auto *g = args.Find("groups")) {
    if (!g->IsArray())
      return spec_error("parameter 'groups' must be an array of 1..16 group "
                        "name strings");
    const auto &arr = g->GetArray();
    if (arr.empty() || arr.size() > 16)
      return spec_error("parameter 'groups' must contain 1..16 group names");
    for (size_t i = 0; i < arr.size(); i++) {
      if (!arr[i].IsString() || arr[i].GetString().empty())
        return spec_error("groups[" + std::to_string(i) +
                          "] must be a non-empty string");
      groups.push_back(arr[i].GetString());
    }
  }
  struct BundleConn {
    std::string sig;
    std::string target;
    std::string method;
    bool persist = true;
  };
  std::vector<BundleConn> connections;
  if (auto *c = args.Find("connections")) {
    if (!c->IsArray())
      return spec_error("parameter 'connections' must be an array of {signal, "
                        "target_path, method, persist} objects");
    const auto &arr = c->GetArray();
    for (size_t i = 0; i < arr.size(); i++) {
      const std::string loc = "connections[" + std::to_string(i) + "]";
      if (!arr[i].IsObject())
        return spec_error(loc + " must be an object");
      auto *s = arr[i].Find("signal");
      auto *tp = arr[i].Find("target_path");
      auto *m = arr[i].Find("method");
      if (!s || !s->IsString() || s->GetString().empty())
        return spec_error(loc + ".signal must be a non-empty string");
      if (!tp || !tp->IsString() || tp->GetString().empty())
        return spec_error(loc + ".target_path must be a non-empty string");
      if (!m || !m->IsString() || m->GetString().empty())
        return spec_error(loc + ".method must be a non-empty string");
      BundleConn conn;
      conn.sig = s->GetString();
      conn.target = tp->GetString();
      conn.method = m->GetString();
      if (auto *p = arr[i].Find("persist")) {
        if (!p->IsBool())
          return spec_error(loc + ".persist must be a boolean");
        conn.persist = p->GetBool();
      }
      connections.push_back(std::move(conn));
    }
  }
  bool want_owner = true;
  if (auto *o = args.Find("owner")) {
    if (!o->IsBool())
      return spec_error("parameter 'owner' must be a boolean");
    want_owner = o->GetBool();
  }
  bool dry_run = false;
  for (const char *flag : {"dry_run", "preview"}) {
    if (auto *f = args.Find(flag)) {
      if (!f->IsBool())
        return spec_error(std::string("parameter '") + flag +
                          "' must be a boolean");
      dry_run = dry_run || f->GetBool();
    }
  }
  auto *cdbs = godot::ClassDBSingleton::get_singleton();
  if (!cdbs)
    return spec_error("ClassDB singleton not available");
  if (!cdbs->is_parent_class(godot::StringName(type.c_str()),
                             godot::StringName("Node"))) {
    godot_autopilot::util::JsonValue e = spec_error(type + " is not a Node subclass");
    e["rolled_back"] = godot_autopilot::util::JsonValue(false);
    return e;
  }
  auto *editor = godot::EditorInterface::get_singleton();
  if (!editor)
    return spec_error("EditorInterface not available");
  godot::Node *scene_root = editor->get_edited_scene_root();
  const util::EditedSceneInfo scene_info = util::edited_scene_info();
  std::string create_parent = parent_path;
  if (create_parent.empty() && scene_root)
    create_parent = util::to_std(scene_root->get_name());
  if (dry_run) {
    if (!parent_path.empty()) {
      std::string hint;
      if (!util::resolve_scene_node(parent_path, scene_root, &hint)) {
        godot_autopilot::util::JsonValue e =
            spec_error("parent node not found: " + parent_path + " — " + hint);
        e["rolled_back"] = godot_autopilot::util::JsonValue(false);
        return e;
      }
    }
    std::string preview_path =
        create_parent.empty() ? name : create_parent + "/" + name;
    godot_autopilot::util::JsonValue inner(godot_autopilot::util::JsonValue::object_tag);
    inner["mode"] = godot_autopilot::util::JsonValue("dry_run");
    inner["path"] = godot_autopilot::util::JsonValue(preview_path);
    inner["type"] = godot_autopilot::util::JsonValue(type);
    godot_autopilot::util::JsonValue preview_applied(godot_autopilot::util::JsonValue::array_tag);
    if (properties) {
      for (const auto &kv : *properties)
        preview_applied.PushBack(godot_autopilot::util::JsonValue(kv.first));
    }
    inner["applied"] = std::move(preview_applied);
    inner["groups_connected"] =
        godot_autopilot::util::JsonValue(static_cast<int64_t>(groups.size()));
    inner["signals_connected"] =
        godot_autopilot::util::JsonValue(static_cast<int64_t>(connections.size()));
    inner["undo"] =
        godot_autopilot::util::JsonValue("delete node " + preview_path + " (delete_scene_node)");
    inner["writable"] = godot_autopilot::util::JsonValue(true);
    inner["note"] = godot_autopilot::util::JsonValue(
        "dry_run only validates parameters without writing to the scene");
    util::add_scene_info_fields(inner, scene_info);
    godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
    r["result"] = std::move(inner);
    util::add_scene_info_fields(r, scene_info);
    return r;
  }
  godot_autopilot::util::JsonValue create_args(godot_autopilot::util::JsonValue::object_tag);
  create_args["type"] = godot_autopilot::util::JsonValue(type);
  create_args["name"] = godot_autopilot::util::JsonValue(name);
  if (!create_parent.empty())
    create_args["parent_path"] = godot_autopilot::util::JsonValue(create_parent);
  godot_autopilot::util::JsonValue created =
      tools::invoke_tool("create_scene_node", create_args);
  if (auto *err = created.Find("error")) {
    godot_autopilot::util::JsonValue e = spec_error(
        err->IsString() ? err->GetString() : created.Dump());
    e["rolled_back"] = godot_autopilot::util::JsonValue(false);
    return e;
  }
  std::string bundle_path;
  if (auto *res = created.Find("result")) {
    if (auto *p = res->Find("path"); p && p->IsString())
      bundle_path = p->GetString();
  }
  if (bundle_path.empty()) {
    godot_autopilot::util::JsonValue e =
        spec_error("create_scene_node returned no node path; aborting bundle");
    e["rolled_back"] = godot_autopilot::util::JsonValue(false);
    return e;
  }
  uint64_t bundle_root_id = 0;
  {
    auto *ed = godot::EditorInterface::get_singleton();
    godot::Node *root_now = ed ? ed->get_edited_scene_root() : nullptr;
    if (godot::Node *created = util::resolve_scene_node(bundle_path, root_now))
      bundle_root_id = created->get_instance_id();
  }
  auto rollback_bundle = [&]() {
    godot::Node *top = nullptr;
    if (bundle_root_id != 0) {
      top = godot::Object::cast_to<godot::Node>(
          godot::ObjectDB::get_instance(bundle_root_id));
    }
    if (!top || !top->is_inside_tree()) {
      auto *ed = godot::EditorInterface::get_singleton();
      godot::Node *root_now = ed ? ed->get_edited_scene_root() : nullptr;
      top = util::resolve_scene_node(bundle_path, root_now);
    }
    if (top)
      spec_rollback_subtree(top);
  };
  auto bundle_step_error = [&](const std::string &msg) {
    rollback_bundle();
    godot_autopilot::util::JsonValue e = spec_error(msg + "; whole subtree rolled back with no leftovers");
    e["rolled_back"] = godot_autopilot::util::JsonValue(true);
    LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                              "spawn_node_bundle rolled back");
    return e;
  };
  std::vector<std::string> applied_names;
  if (properties && !properties->GetObject().empty()) {
    godot_autopilot::util::JsonValue batch_args(godot_autopilot::util::JsonValue::object_tag);
    batch_args["path"] = godot_autopilot::util::JsonValue(bundle_path);
    batch_args["properties"] = *properties;
    batch_args["atomic"] = godot_autopilot::util::JsonValue(true);
    godot_autopilot::util::JsonValue batch_result =
        tools::invoke_tool("set_properties_batch", batch_args);
    if (auto *err = batch_result.Find("error"))
      return bundle_step_error(err->IsString() ? err->GetString()
                                               : batch_result.Dump());
    if (auto *ap = batch_result.Find("applied_properties");
        ap && ap->IsArray()) {
      for (const auto &item : ap->GetArray()) {
        if (item.IsString())
          applied_names.push_back(item.GetString());
      }
    }
  }
  if (has_script) {
    godot_autopilot::util::JsonValue script_args(godot_autopilot::util::JsonValue::object_tag);
    script_args["node_path"] = godot_autopilot::util::JsonValue(bundle_path);
    script_args["script_path"] = godot_autopilot::util::JsonValue(script_path);
    godot_autopilot::util::JsonValue script_result =
        tools::invoke_tool("attach_script_to_node", script_args);
    if (auto *err = script_result.Find("error"))
      return bundle_step_error(err->IsString() ? err->GetString()
                                               : script_result.Dump());
  }
  int64_t groups_connected = 0;
  for (const auto &group_name : groups) {
    godot_autopilot::util::JsonValue group_args(godot_autopilot::util::JsonValue::object_tag);
    group_args["action"] = godot_autopilot::util::JsonValue("add");
    group_args["node_path"] = godot_autopilot::util::JsonValue(bundle_path);
    group_args["group_name"] = godot_autopilot::util::JsonValue(group_name);
    godot_autopilot::util::JsonValue group_result =
        tools::invoke_tool("node_group", group_args);
    if (auto *err = group_result.Find("error"))
      return bundle_step_error(err->IsString() ? err->GetString()
                                               : group_result.Dump());
    groups_connected++;
  }
  int64_t signals_connected = 0;
  for (const auto &conn : connections) {
    godot_autopilot::util::JsonValue conn_args(godot_autopilot::util::JsonValue::object_tag);
    conn_args["source_path"] = godot_autopilot::util::JsonValue(bundle_path);
    conn_args["signal"] = godot_autopilot::util::JsonValue(conn.sig);
    conn_args["target_path"] = godot_autopilot::util::JsonValue(conn.target);
    conn_args["method"] = godot_autopilot::util::JsonValue(conn.method);
    conn_args["persist"] = godot_autopilot::util::JsonValue(conn.persist);
    godot_autopilot::util::JsonValue conn_result =
        tools::invoke_tool("signal_connect", conn_args);
    if (auto *err = conn_result.Find("error"))
      return bundle_step_error(err->IsString() ? err->GetString()
                                               : conn_result.Dump());
    signals_connected++;
  }
  godot::Node *scene_root_now = editor->get_edited_scene_root();
  godot::Node *bundle_node =
      util::resolve_scene_node(bundle_path, scene_root_now);
  std::string actual_type = type;
  if (bundle_node)
    actual_type = util::to_std(bundle_node->get_class());
  if (bundle_node && bundle_node != scene_root_now) {
    if (want_owner) {
      if (!bundle_node->get_owner() && scene_root_now)
        bundle_node->set_owner(scene_root_now);
    } else if (bundle_node->get_owner()) {
      bundle_node->set_owner(nullptr);
    }
  }
  scene_dirty_tracker::mark_scene_modified();
  const util::EditedSceneInfo scene_info_now = util::edited_scene_info();
  godot_autopilot::util::JsonValue inner(godot_autopilot::util::JsonValue::object_tag);
  inner["path"] = godot_autopilot::util::JsonValue(bundle_path);
  inner["type"] = godot_autopilot::util::JsonValue(actual_type);
  godot_autopilot::util::JsonValue applied(godot_autopilot::util::JsonValue::array_tag);
  for (const auto &applied_name : applied_names)
    applied.PushBack(godot_autopilot::util::JsonValue(applied_name));
  inner["applied"] = std::move(applied);
  inner["groups_connected"] = godot_autopilot::util::JsonValue(groups_connected);
  inner["signals_connected"] = godot_autopilot::util::JsonValue(signals_connected);
  inner["undo"] =
      godot_autopilot::util::JsonValue("delete node " + bundle_path + " (delete_scene_node)");
  util::add_scene_info_fields(inner, scene_info_now);
  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["result"] = std::move(inner);
  util::add_scene_info_fields(r, scene_info_now);
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "spawn_node_bundle completed");
  return r;
}

} // namespace scene_spec_ops
} // namespace godot_autopilot
