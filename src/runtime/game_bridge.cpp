#include "game_bridge.hpp"

#include "core/config.hpp"
#include "core/editor_coords.hpp"
#include "core/observability/game_monitor.hpp"
#include "core/observability/log_system.hpp"
#include "gda_protocol.hpp"
#include "runtime/error_cursor.hpp"
#include "runtime/game_node_count.hpp"
#include "runtime/runtime_budget.hpp"
#include "tools/domains/capture/capture_ops.hpp"
#include "tools/domains/editor/editor_ui_ops.hpp"
#include "tools/base/tool_base.hpp"
#include "util/error_util.hpp"
#include "util/input_guards.hpp"
#include "util/json_godot.hpp"
#include "util/variant_json.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/engine_debugger.hpp>
#include <godot_cpp/classes/expression.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/canvas_item.hpp>
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/logger.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/scene_tree_timer.hpp>
#include <godot_cpp/classes/script_backtrace.hpp>
#include <godot_cpp/classes/tween.hpp>
#include <godot_cpp/classes/property_tweener.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/node_path.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/rect2i.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/variant.hpp>
#include "util/json_value.hpp"
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace godot_autopilot {
namespace runtime {
namespace game_bridge {

namespace {

struct ResponseBinding {
  std::string op;
  bool is_cancel = false;
};

std::mutex g_response_binding_mtx;
std::unordered_map<int64_t, ResponseBinding> g_response_bindings;
constexpr size_t kMaxResponseBindings = 512;

void record_response_binding(int64_t request_id, const std::string &op,
                             bool is_cancel) {
  if (request_id == 0)
    return;
  std::lock_guard<std::mutex> lock(g_response_binding_mtx);
  if (g_response_bindings.size() > kMaxResponseBindings)
    g_response_bindings.clear();
  g_response_bindings[request_id] = ResponseBinding{op, is_cancel};
}

} // namespace

JV error_result(const std::string &message) {
  JV r(JV::object_tag);
  r["error"] = JV(message);
  return r;
}

JV bridge_ok_result(JV result) {
  JV r(JV::object_tag);
  r["result"] = result;
  r["data"] = std::move(result);
  return r;
}

void attach_capture_frame_fields(JV &body, int64_t when_satisfied_frame,
                                 int64_t captured_frame) {
  if (!body.IsObject())
    return;
  const char *payload_keys[] = {"result", "data"};
  bool attached = false;
  for (const char *key : payload_keys) {
    JV *payload = body.Find(key);
    if (payload != nullptr && payload->IsObject()) {
      (*payload)["when_satisfied_frame"] = JV(when_satisfied_frame);
      (*payload)["captured_frame"] = JV(captured_frame);
      attached = true;
    }
  }
  if (!attached) {
    body["when_satisfied_frame"] = JV(when_satisfied_frame);
    body["captured_frame"] = JV(captured_frame);
  }
}

godot::SceneTree *get_scene_tree() {
  auto *engine = godot::Engine::get_singleton();
  if (!engine)
    return nullptr;
  return godot::Object::cast_to<godot::SceneTree>(engine->get_main_loop());
}

godot::Node *resolve_node(const std::string &node_path) {
  godot::SceneTree *tree = get_scene_tree();
  if (!tree)
    return nullptr;
  if (node_path.empty())
    return tree->get_current_scene();
  godot::NodePath path(godot::String(node_path.c_str()));
  if (auto *current = tree->get_current_scene()) {
    if (auto *node = current->get_node_or_null(path))
      return node;
  }
  return tree->get_root()->get_node_or_null(path);
}

JV op_scene_tree(const JV &params);

namespace {

godot::String gda_string(const std::string_view &sv) {
  return godot::String(std::string(sv).c_str());
}

uint64_t g_last_activity_ms = 0;

struct GameErrorEntry {
  int hr, min, sec, msec;
  std::string file, func;
  int line;
  std::string error, descr;
  bool is_warning;
  std::vector<std::string> stack;
  uint64_t seq;
};

struct GameOutputEntry {
  std::string text;
  int type;
};

std::mutex g_buffer_mtx;
std::vector<GameErrorEntry> g_error_buffer;
std::vector<GameOutputEntry> g_output_buffer;

uint64_t g_error_seq = 0;

void push_game_output(const std::string &text, int type) {
  std::lock_guard<std::mutex> lock(g_buffer_mtx);
  g_output_buffer.push_back({text, type});
  if (g_output_buffer.size() > GDA_OUTPUT_BUFFER_MAX) {
    g_output_buffer.erase(g_output_buffer.begin());
  }
}

} // namespace

void push_game_error(const std::string &file, const std::string &func, int line,
                     const std::string &error, const std::string &descr,
                     bool is_warning, std::vector<std::string> stack) {
  uint64_t time = godot::Time::get_singleton()
                      ? godot::Time::get_singleton()->get_ticks_msec()
                      : 0;
  std::lock_guard<std::mutex> lock(g_buffer_mtx);
  g_error_buffer.push_back(
      {static_cast<int>(time / 3600000), static_cast<int>((time / 60000) % 60),
       static_cast<int>((time / 1000) % 60), static_cast<int>(time % 1000),
       file, func, line, error, descr, is_warning, std::move(stack),
       ++g_error_seq});
  if (g_error_buffer.size() > GDA_ERROR_BUFFER_MAX) {
    g_error_buffer.erase(g_error_buffer.begin());
  }
}

uint64_t current_error_seq() {
  std::lock_guard<std::mutex> lock(g_buffer_mtx);
  return g_error_seq;
}

EvalErrorDelta eval_error_delta(uint64_t since_seq) {
  EvalErrorDelta delta;
  delta.structured = JV(JV::object_tag);
  {
    std::lock_guard<std::mutex> lock(g_buffer_mtx);
    for (const GameErrorEntry &e : g_error_buffer) {
      if (e.seq <= since_seq)
        continue;
      std::string line;
      if (!e.file.empty()) {
        line = e.file;
        if (e.line > 0)
          line += ":" + std::to_string(e.line);
        line += " - ";
      }
      line += e.error;
      if (!e.descr.empty())
        line += ": " + e.descr;
      if (!delta.text.empty())
        delta.text += "\n";
      delta.text += line;
      if (delta.structured.Empty()) {
        if (!e.file.empty())
          delta.structured["file"] = JV(e.file);
        if (e.line > 0)
          delta.structured["line"] = JV(static_cast<int64_t>(e.line));
        if (!e.error.empty())
          delta.structured["message"] = JV(e.error);
      }
    }
  }
  return delta;
}

std::string truncate_error_text(const std::string &text) {
  if (text.size() > GDA_EVAL_TRUNCATE_BYTES) {
    return text.substr(0, GDA_EVAL_TRUNCATE_BYTES) + "\n...(truncated, total " +
           std::to_string(text.size()) + " bytes)";
  }
  return text;
}

void append_eval_runtime_errors(JV &body, uint64_t since_seq) {
  EvalErrorDelta delta = eval_error_delta(since_seq);
  if (delta.text.empty())
    return;
  body["runtime_error"] = JV(true);
  body["error_details"] = JV(truncate_error_text(delta.text));
  if (!delta.structured.Empty()) {
    body["structured_error"] = std::move(delta.structured);
  }
}

namespace {

constexpr int32_t ENGINE_ERROR_TYPE_ERR_WARNING = 3;

class GameBridgeLogger : public godot::Logger {
  GDCLASS(GameBridgeLogger, godot::Logger)

protected:
  static void _bind_methods() {}

public:
  void _log_error(const godot::String &p_function, const godot::String &p_file,
                  int32_t p_line, const godot::String &p_code,
                  const godot::String &p_rationale, bool p_editor_notify,
                  int32_t p_error_type,
                  const godot::TypedArray<godot::Ref<godot::ScriptBacktrace>>
                      &p_script_backtraces) override {
    (void)p_editor_notify;
    (void)p_script_backtraces;
    push_game_error(util::to_std(p_file), util::to_std(p_function), p_line,
                    util::to_std(p_code), util::to_std(p_rationale),
                    p_error_type == ENGINE_ERROR_TYPE_ERR_WARNING, {});
  }

  void _log_message(const godot::String &p_message, bool p_error) override {
    if (p_error) {
      push_game_error("", "", 0, util::to_std(p_message), "", false, {});
    } else {
      push_game_output(util::to_std(p_message), 0);
    }
  }
};

void append_activity_fields(JV &r) {
  r[GDA_FIELD_LAST_ACTIVITY_MS] = JV(static_cast<int64_t>(g_last_activity_ms));
  bool healthy = true;
  if (g_last_activity_ms != 0 && godot::Time::get_singleton()) {
    uint64_t now_ms = godot::Time::get_singleton()->get_ticks_msec();
    healthy = (now_ms - g_last_activity_ms) <
              static_cast<uint64_t>(GDA_HEALTHY_ACTIVITY_THRESHOLD_MS);
  }
  r[GDA_FIELD_HEALTHY] = JV(healthy);
}

JV op_status() {
  JV r(JV::object_tag);
  auto *engine = godot::Engine::get_singleton();
  if (engine) {
    godot::Dictionary version_info = engine->get_version_info();
    if (version_info.has("string")) {
      r["version"] = JV(util::to_std(godot::String(version_info["string"])));
    }
    r["fps"] = JV(engine->get_frames_per_second());
    r["physics_frame"] = JV(static_cast<int64_t>(engine->get_physics_frames()));
  }
  append_activity_fields(r);
  if (auto *tree = get_scene_tree()) {
    r["paused"] = JV(tree->is_paused());
    r["node_count"] = JV(node_count::user_node_count(tree));
    const int64_t instrumentation = node_count::instrumentation_node_count(tree);
    if (instrumentation > 0)
      r["instrumentation_node_count"] = JV(instrumentation);
    godot::Node *current = tree->get_current_scene();
    if (current) {
      godot::String scene_path = current->get_scene_file_path();
      if (scene_path.is_empty())
        scene_path = godot::String(current->get_name());
      r["scene"] = JV(util::to_std(scene_path));
    } else {
      r["scene"] = JV("");
    }
  }
  return bridge_ok_result(std::move(r));
}

JV op_ping() {
  JV r(JV::object_tag);
  auto *engine = godot::Engine::get_singleton();
  if (engine) {
    r["physics_frame"] = JV(static_cast<int64_t>(engine->get_physics_frames()));
    r["process_frame"] = JV(static_cast<int64_t>(engine->get_process_frames()));
  }
  append_activity_fields(r);
  return r;
}

JV op_cancel(const JV &params) {
  auto *rid_p = params.Find(GDA_FIELD_REQUEST_ID);
  if (!rid_p || !rid_p->IsInt()) {
    return error_result("cancel requires request_id (integer)");
  }
  int64_t target = rid_p->GetInt();
  JV r(JV::object_tag);
  auto it = g_cancel_handlers.find(target);
  if (it == g_cancel_handlers.end()) {
    r[GDA_FIELD_CANCELLED] = JV(false);
    r["reason"] =
        JV("no pending operation for request_id " + std::to_string(target));
    return r;
  }

  std::function<void()> handler = std::move(it->second);
  g_cancel_handlers.erase(it);
  handler();
  r[GDA_FIELD_CANCELLED] = JV(true);
  return r;
}

double json_double(const JV &value) {
  return value.IsInt() ? static_cast<double>(value.GetInt())
                       : value.GetDouble();
}

JV capture_error(const std::string &code, const std::string &message) {
  JV error = error_result(message);
  JV details(JV::object_tag);
  details["code"] = JV(code);
  error["structured_error"] = std::move(details);
  return error;
}

constexpr int64_t kCaptureMaxDimensionMin = 64;
constexpr int64_t kCaptureMaxDimensionMax = 4096;

constexpr int MAX_TREE_DEPTH = 64;

constexpr int64_t GDA_UI_ELEMENTS_DEFAULT = 100;
constexpr int64_t GDA_UI_ELEMENTS_MAX = 1000;

struct UiElement {
  std::string path;
  std::string type;
  std::string text;
  std::string mouse_filter;
  int32_t z_index = 0;
  bool has_text = false;
  bool visible = true;
  double x = 0.0;
  double y = 0.0;
  double w = 0.0;
  double h = 0.0;
};

const char *ui_mouse_filter_name(godot::Control::MouseFilter filter) {
  switch (filter) {
  case godot::Control::MOUSE_FILTER_PASS:
    return "PASS";
  case godot::Control::MOUSE_FILTER_IGNORE:
    return "IGNORE";
  default:
    return "STOP";
  }
}

struct UiElementFilter {
  bool has_filter = false;
  std::string filter_lower;
  std::vector<std::string> types;
  bool visible_only = false;
};

bool ui_element_matches_filter(const UiElement &element,
                               const UiElementFilter &filter) {
  if (filter.visible_only && !element.visible)
    return false;
  if (!filter.types.empty()) {
    bool type_match = false;
    for (const std::string &type : filter.types) {
      if (element.type == type) {
        type_match = true;
        break;
      }
    }
    if (!type_match)
      return false;
  }
  if (filter.has_filter) {
    std::string haystack = element.path + "\n" + element.type + "\n";
    if (element.has_text)
      haystack += element.text;
    if (util::ascii_lowercase(haystack).find(filter.filter_lower) == std::string::npos)
      return false;
  }
  return true;
}

bool ui_hit_matches_target(godot::Control *target, godot::Control *hovered) {
  if (!target || !hovered)
    return false;
  if (target == hovered)
    return true;
  return target->is_ancestor_of(hovered);
}

void walk_ui_elements(godot::Node *node, int depth, int64_t max_elements,
                      const UiElementFilter &filter,
                      std::vector<UiElement> &elements, bool &truncated) {
  if (truncated || depth > MAX_TREE_DEPTH)
    return;
  if (auto *ctrl = godot::Object::cast_to<godot::Control>(node)) {
    UiElement element;
    element.path = util::to_std(godot::String(node->get_path()));
    element.type = util::to_std(godot::String(node->get_class()));
    element.mouse_filter = ui_mouse_filter_name(ctrl->get_mouse_filter());
    element.z_index = ctrl->get_z_index();
    element.visible = ctrl->is_visible_in_tree();
    godot::Variant text_value = ctrl->get("text");
    if (text_value.get_type() == godot::Variant::STRING) {
      element.has_text = true;
      element.text = util::to_std(static_cast<godot::String>(text_value));
    }
    godot::Rect2 rect = ctrl->get_global_rect();
    element.x = rect.position.x;
    element.y = rect.position.y;
    element.w = rect.size.x;
    element.h = rect.size.y;
    if (ui_element_matches_filter(element, filter)) {
      if (static_cast<int64_t>(elements.size()) >= max_elements) {
        truncated = true;
        return;
      }
      elements.push_back(std::move(element));
    }
  }
  int64_t child_count = node->get_child_count();
  for (int64_t i = 0; i < child_count; i++)
    walk_ui_elements(node->get_child(i), depth + 1, max_elements, filter,
                     elements, truncated);
}

std::vector<UiElement> collect_ui_elements(godot::Node *root,
                                           int64_t max_elements,
                                           const UiElementFilter &filter,
                                           bool &truncated) {
  std::vector<UiElement> elements;
  truncated = false;
  if (!root)
    return elements;
  walk_ui_elements(root, 0, max_elements, filter, elements, truncated);
  return elements;
}

std::vector<const UiElement *> find_ui_elements_by_text(
    const std::vector<UiElement> &elements, const std::string &text) {
  std::vector<const UiElement *> exact;
  std::vector<const UiElement *> partial;
  for (const UiElement &element : elements) {
    if (!element.visible || !element.has_text)
      continue;
    if (element.text == text)
      exact.push_back(&element);
    else if (element.text.find(text) != std::string::npos)
      partial.push_back(&element);
  }
  if (!exact.empty())
    return exact;
  return partial;
}

const UiElement *find_ui_element(const std::vector<UiElement> &elements,
                                 const std::string &path) {
  for (const UiElement &element : elements) {
    if (element.path == path)
      return &element;
  }
  const std::string suffix = "/" + path;
  for (const UiElement &element : elements) {
    if (element.path.size() >= suffix.size() &&
        element.path.compare(element.path.size() - suffix.size(),
                             suffix.size(), suffix) == 0)
      return &element;
  }
  return nullptr;
}

constexpr int64_t kCaptureScaleMin = 1;
constexpr int64_t kCaptureScaleMax = 8;

struct CaptureRequest {
  bool has_region = false;
  double region_x = 0.0;
  double region_y = 0.0;
  double region_w = 0.0;
  double region_h = 0.0;
  int64_t max_dimension = 0;
  int64_t scale = 1;
  bool annotate = false;
  std::vector<std::string> annotate_nodes;
  int64_t annotate_nodes_max = 50;
  int64_t after_frames = 0;
  std::string when;
  int64_t timeout_ms = GDA_DEFAULT_TIMEOUT_MS;
};

JV parse_capture_request(const JV &params, CaptureRequest *out) {
  if (auto *region_p = params.Find("region")) {
    if (!region_p->IsObject())
      return error_result("capture region must be an object with numeric x, y, "
                          "width and height");
    const JV *rx = region_p->Find("x");
    const JV *ry = region_p->Find("y");
    const JV *rw = region_p->Find("width");
    const JV *rh = region_p->Find("height");
    if (!rx || !ry || !rw || !rh || !rx->IsNumber() || !ry->IsNumber() ||
        !rw->IsNumber() || !rh->IsNumber())
      return error_result("capture region must be an object with numeric x, y, "
                          "width and height");
    out->region_x = json_double(*rx);
    out->region_y = json_double(*ry);
    out->region_w = json_double(*rw);
    out->region_h = json_double(*rh);
    if (out->region_w <= 0.0 || out->region_h <= 0.0)
      return error_result(
          "capture region width and height must be greater than 0");
    out->has_region = true;
  }

  if (auto *md_p = params.Find("max_dimension")) {
    if (!md_p->IsInt())
      return error_result("capture max_dimension must be an integer");
    out->max_dimension = md_p->GetInt();
    if (out->max_dimension < kCaptureMaxDimensionMin ||
        out->max_dimension > kCaptureMaxDimensionMax)
      return error_result("capture max_dimension out of range (64-4096): " +
                          std::to_string(out->max_dimension));
  }

  if (auto *scale_p = params.Find("scale")) {
    if (!scale_p->IsInt() || scale_p->GetInt() < kCaptureScaleMin ||
        scale_p->GetInt() > kCaptureScaleMax)
      return error_result("scale must be an integer between 1 and 8");
    out->scale = scale_p->GetInt();
  }

  if (auto *annotate_p = params.Find("annotate")) {
    if (!annotate_p->IsBool())
      return error_result("capture annotate must be a boolean");
    out->annotate = annotate_p->GetBool();
  }

  if (auto *max_p = params.Find("annotate_nodes_max")) {
    if (!max_p->IsInt() || max_p->GetInt() < 1 || max_p->GetInt() > 50)
      return error_result(
          "capture annotate_nodes_max must be an integer between 1 and 50");
    out->annotate_nodes_max = max_p->GetInt();
  }

  if (auto *nodes_p = params.Find("annotate_nodes")) {
    if (!nodes_p->IsArray())
      return error_result("capture annotate_nodes must be an array of strings");
    const auto &items = nodes_p->GetArray();
    if (items.empty() || items.size() > 50)
      return error_result(
          "capture annotate_nodes must contain 1-50 paths");
    for (const auto &item : items) {
      if (!item.IsString() || item.GetString().empty())
        return error_result(
            "capture annotate_nodes must be an array of non-empty strings");
      out->annotate_nodes.push_back(item.GetString());
    }
    if (out->annotate_nodes.size() >
        static_cast<size_t>(out->annotate_nodes_max))
      return error_result("annotate_nodes exceeds annotate_nodes_max (" +
                          std::to_string(out->annotate_nodes.size()) + " > " +
                          std::to_string(out->annotate_nodes_max) + ")");
  }

  if (auto *after_p = params.Find("after_frames")) {
    if (!after_p->IsInt() || after_p->GetInt() < 0)
      return error_result(
          "after_frames must be an integer greater than or equal to 0");
    out->after_frames = after_p->GetInt();
  }

  if (auto *when_p = params.Find("when")) {
    if (!when_p->IsString())
      return error_result("when must be a string");
    out->when = when_p->GetString();
  }

  if (auto *timeout_p = params.Find("timeout_ms")) {
    if (!timeout_p->IsInt() || timeout_p->GetInt() <= 0)
      return error_result("capture timeout_ms must be a positive integer");
    out->timeout_ms = timeout_p->GetInt();
    if (out->timeout_ms > GDA_MAX_TIMEOUT_MS)
      out->timeout_ms = GDA_MAX_TIMEOUT_MS;
  }
  return JV();
}

namespace {

constexpr size_t kNodeMarkBudget = 200;

void fill_rect_clamped_blue(const godot::Ref<godot::Image> &image, int image_w,
                                int image_h, int x, int y, int w, int h,
                                const godot::Color &color) {
  const int x0 = std::max(0, std::min(x, image_w));
  const int y0 = std::max(0, std::min(y, image_h));
  const int x1 = std::max(0, std::min(x + w, image_w));
  const int y1 = std::max(0, std::min(y + h, image_h));
  if (x1 <= x0 || y1 <= y0)
    return;
  image->fill_rect(godot::Rect2i(x0, y0, x1 - x0, y1 - y0), color);
}

void draw_blue_annotations(const godot::Ref<godot::Image> &image,
                           const std::vector<editor_ui_ops::MarkRect> &marks) {
  if (image.is_null() || marks.empty())
    return;
  const godot::Image::Format format = image->get_format();
  if (format != godot::Image::FORMAT_RGBA8 &&
      format != godot::Image::FORMAT_RGB8)
    return;
  const int image_w = image->get_width();
  const int image_h = image->get_height();
  if (image_w <= 0 || image_h <= 0)
    return;
  static const uint8_t kDigits[10][5] = {
      {0x7, 0x5, 0x5, 0x5, 0x7}, {0x2, 0x6, 0x2, 0x2, 0x7},
      {0x7, 0x1, 0x7, 0x4, 0x7}, {0x7, 0x1, 0x7, 0x1, 0x7},
      {0x5, 0x5, 0x7, 0x1, 0x1}, {0x7, 0x4, 0x7, 0x1, 0x7},
      {0x7, 0x4, 0x7, 0x5, 0x7}, {0x7, 0x1, 0x2, 0x2, 0x2},
      {0x7, 0x5, 0x7, 0x5, 0x7}, {0x7, 0x5, 0x7, 0x1, 0x7},
  };
  const godot::Color box_color(0.25f, 0.55f, 1.0f, 1.0f);
  const godot::Color label_bg(0.05f, 0.1f, 0.25f, 1.0f);
  const godot::Color digit_color(1.0f, 1.0f, 1.0f, 1.0f);
  constexpr int kScale = 2;
  for (const auto &mark : marks) {
    const int rx = static_cast<int>(std::lround(mark.x));
    const int ry = static_cast<int>(std::lround(mark.y));
    int rw = static_cast<int>(std::lround(mark.w));
    int rh = static_cast<int>(std::lround(mark.h));
    if (rw <= 0 || rh <= 0) {
      continue;
    }
    fill_rect_clamped_blue(image, image_w, image_h, rx, ry, rw, 1, box_color);
    fill_rect_clamped_blue(image, image_w, image_h, rx, ry + rh - 1, rw, 1,
                           box_color);
    fill_rect_clamped_blue(image, image_w, image_h, rx, ry, 1, rh, box_color);
    fill_rect_clamped_blue(image, image_w, image_h, rx + rw - 1, ry, 1, rh,
                           box_color);
    const std::string label = std::to_string(mark.id);
    const int digits = static_cast<int>(label.size());
    if (digits == 0)
      continue;
    const int label_x = rx + 2;
    const int label_y = ry + 2;
    fill_rect_clamped_blue(image, image_w, image_h, label_x, label_y,
                           digits * 4 * kScale + 2, 5 * kScale + 2, label_bg);
    for (int d = 0; d < digits; ++d) {
      const char ch = label[static_cast<size_t>(d)];
      if (ch < '0' || ch > '9')
        continue;
      const int digit = ch - '0';
      const int ox = label_x + 1 + d * 4 * kScale;
      const int oy = label_y + 1;
      for (int row = 0; row < 5; ++row) {
        const uint8_t bits = kDigits[digit][row];
        for (int col = 0; col < 3; ++col) {
          if ((bits & (1u << (2 - col))) == 0)
            continue;
          for (int sy = 0; sy < kScale; ++sy)
            for (int sx = 0; sx < kScale; ++sx) {
              const int px = ox + col * kScale + sx;
              const int py = oy + row * kScale + sy;
              if (px < 0 || px >= image_w || py < 0 || py >= image_h)
                continue;
              image->set_pixel(px, py, digit_color);
            }
        }
      }
    }
  }
}

void collect_game_paths(godot::Node *node, std::vector<std::string> &out,
                        size_t cap) {
  if (!node || out.size() >= cap)
    return;
  out.push_back(util::to_std(godot::String(node->get_path())));
  const int64_t n = node->get_child_count();
  for (int64_t i = 0; i < n && out.size() < cap; ++i)
    collect_game_paths(node->get_child(i), out, cap);
}

godot::Node *resolve_game_node_suffixed(godot::Node *root,
                                        const std::string &path) {
  if (!root)
    return nullptr;
  if (godot::Node *direct = resolve_node(path))
    return direct;
  const std::string suffix = "/" + path;
  std::vector<godot::Node *> stack;
  stack.push_back(root);
  while (!stack.empty()) {
    godot::Node *node = stack.back();
    stack.pop_back();
    const std::string node_path =
        util::to_std(godot::String(node->get_path()));
    if (node_path == path)
      return node;
    if (node_path.size() >= suffix.size() &&
        node_path.compare(node_path.size() - suffix.size(), suffix.size(),
                          suffix) == 0)
      return node;
    const int64_t n = node->get_child_count();
    for (int64_t i = 0; i < n; ++i)
      if (godot::Node *child = node->get_child(i))
        stack.push_back(child);
  }
  return nullptr;
}

struct GameNodeRect {
  bool ok = false;
  std::string type;
  double x = 0.0;
  double y = 0.0;
  double w = 0.0;
  double h = 0.0;
  bool visible = true;
  bool behind = false;
  bool drawable = false;
  std::string error;
};

GameNodeRect game_node_viewport_rect(godot::Node *node,
                                     godot::Viewport *viewport,
                                     godot::Camera3D *camera) {
  GameNodeRect out;
  if (!node || !viewport) {
    out.error = "viewport incompatible";
    return out;
  }
  out.type = util::to_std(godot::String(node->get_class()));
  if (auto *ctrl = godot::Object::cast_to<godot::Control>(node)) {
    const godot::Rect2 rect = ctrl->get_global_rect();
    out.x = rect.position.x;
    out.y = rect.position.y;
    out.w = rect.size.x;
    out.h = rect.size.y;
    out.visible = ctrl->is_visible_in_tree();
    out.ok = true;
    out.drawable = out.visible && out.w > 0.0 && out.h > 0.0;
    return out;
  }
  if (auto *item = godot::Object::cast_to<godot::CanvasItem>(node)) {
    out.visible = item->is_visible_in_tree();
    const godot::Transform2D canvas = viewport->get_canvas_transform();
    const godot::Vector2 vp = canvas.xform(item->get_global_transform().get_origin());
    out.x = vp.x;
    out.y = vp.y;
    out.w = 0.0;
    out.h = 0.0;
    out.ok = true;
    out.drawable = false;
    return out;
  }
  if (auto *node_3d = godot::Object::cast_to<godot::Node3D>(node)) {
    (void)node_3d;
    if (!camera) {
      out.error = "3D camera not available";
      return out;
    }
    const godot::Vector3 world = node_3d->get_global_transform().get_origin();
    const godot::Vector2 pos = camera->unproject_position(world);
    out.x = pos.x;
    out.y = pos.y;
    out.w = 0.0;
    out.h = 0.0;
    out.visible = true;
    out.behind = camera->is_position_behind(world);
    out.ok = true;
    out.drawable = false;
    return out;
  }
  out.error = "unsupported node type";
  return out;
}

}  // namespace

namespace {

struct UniformColorProbe {
  bool uniform = false;
  std::string color;
};

UniformColorProbe probe_uniform_color(const godot::Ref<godot::Image> &image) {
  UniformColorProbe probe;
  if (image.is_null() || image->is_empty())
    return probe;
  const int width = image->get_width();
  const int height = image->get_height();
  if (width <= 0 || height <= 0)
    return probe;
  const int step_x = std::max(1, width / 64);
  const int step_y = std::max(1, height / 64);
  godot::Color first = image->get_pixel(0, 0);
  const int r0 = static_cast<int>(first.r * 255.0);
  const int g0 = static_cast<int>(first.g * 255.0);
  const int b0 = static_cast<int>(first.b * 255.0);
  const int a0 = static_cast<int>(first.a * 255.0);
  for (int y = 0; y < height; y += step_y) {
    for (int x = 0; x < width; x += step_x) {
      const godot::Color c = image->get_pixel(x, y);
      if (static_cast<int>(c.r * 255.0) != r0 ||
          static_cast<int>(c.g * 255.0) != g0 ||
          static_cast<int>(c.b * 255.0) != b0 ||
          static_cast<int>(c.a * 255.0) != a0) {
        return probe;
      }
    }
  }
  probe.uniform = true;
  char buf[64];
  snprintf(buf, sizeof(buf), "#%02x%02x%02x", r0, g0, b0);
  probe.color = buf;
  return probe;
}

}  // namespace

JV capture_viewport_now(const CaptureRequest &request, int64_t request_id) {
  godot::SceneTree *tree = get_scene_tree();
  if (!tree)
    return error_result("no scene tree");
  godot::Window *root = tree->get_root();
  if (!root)
    return error_result("no root window");
  godot::Ref<godot::Image> image = root->get_texture()->get_image();
  if (image.is_null() || image->is_empty()) {
    return error_result("failed to read viewport texture");
  }
  const int source_width = image->get_width();
  const int source_height = image->get_height();

  const bool has_region = request.has_region;
  const double region_x = request.region_x;
  const double region_y = request.region_y;
  const double region_w = request.region_w;
  const double region_h = request.region_h;

  int applied_region_x = 0;
  int applied_region_y = 0;
  int applied_region_w = 0;
  int applied_region_h = 0;
  if (has_region) {
    const double x0 = std::max(0.0, std::floor(region_x));
    const double y0 = std::max(0.0, std::floor(region_y));
    const double x1 = std::min(static_cast<double>(source_width),
                               std::floor(region_x + region_w));
    const double y1 = std::min(static_cast<double>(source_height),
                               std::floor(region_y + region_h));
    if (x1 - x0 < 1.0 || y1 - y0 < 1.0) {
      return capture_error(
          "region_out_of_bounds",
          "region does not intersect the " + std::to_string(source_width) +
              "x" + std::to_string(source_height) + " captured image");
    }
    applied_region_x = static_cast<int>(x0);
    applied_region_y = static_cast<int>(y0);
    applied_region_w = static_cast<int>(x1 - x0);
    applied_region_h = static_cast<int>(y1 - y0);
    image = image->get_region(godot::Rect2i(applied_region_x, applied_region_y,
                                            applied_region_w,
                                            applied_region_h));
  }

  int final_width = image->get_width();
  int final_height = image->get_height();
  const int cropped_width = final_width;
  const int cropped_height = final_height;
  if (request.scale > 1) {
    const coords::ImageSize scaled = coords::scale_size(
        coords::ImageSize{final_width, final_height},
        static_cast<int>(request.scale));
    if (scaled.width <= 0 || scaled.height <= 0) {
      return capture_error(
          "capture_dimensions_exceeded",
          "scaled capture exceeds the image pixel limit (" +
              std::to_string(final_width) + "x" + std::to_string(final_height) +
              " x" + std::to_string(request.scale) + ")");
    }
    image->resize(scaled.width, scaled.height,
                  godot::Image::INTERPOLATE_NEAREST);
    final_width = scaled.width;
    final_height = scaled.height;
  }
  if (request.max_dimension > 0) {
    const coords::ImageSize fitted = coords::fit_within(
        coords::ImageSize{final_width, final_height},
        static_cast<int>(request.max_dimension));
    if (fitted.width != final_width || fitted.height != final_height) {
      image->resize(fitted.width, fitted.height,
                    godot::Image::INTERPOLATE_BILINEAR);
      final_width = fitted.width;
      final_height = fitted.height;
    }
  }
  if (final_width > GDA_CAPTURE_MAX_DIMENSION ||
      final_height > GDA_CAPTURE_MAX_DIMENSION) {
    return capture_error(
        "capture_dimensions_exceeded",
        "viewport dimensions exceed the capture limit of " +
            std::to_string(GDA_CAPTURE_MAX_DIMENSION) + " pixels per side");
  }

  JV annotated_elements(JV::array_tag);
  if (request.annotate) {
    bool truncated = false;
    const std::vector<UiElement> elements = collect_ui_elements(
        root, GDA_UI_ELEMENTS_MAX, UiElementFilter(), truncated);
    const double scale_x =
        cropped_width > 0 ? static_cast<double>(final_width) / cropped_width
                          : 1.0;
    const double scale_y =
        cropped_height > 0 ? static_cast<double>(final_height) / cropped_height
                           : 1.0;
    const double offset_x = static_cast<double>(applied_region_x);
    const double offset_y = static_cast<double>(applied_region_y);
    std::vector<editor_ui_ops::MarkRect> marks;
    marks.reserve(elements.size());
    int64_t id = 1;
    for (const UiElement &element : elements) {
      const double px = (element.x - offset_x) * scale_x;
      const double py = (element.y - offset_y) * scale_y;
      const double pw = element.w * scale_x;
      const double ph = element.h * scale_y;
      editor_ui_ops::MarkRect mark;
      mark.id = static_cast<int>(id);
      mark.x = px;
      mark.y = py;
      mark.w = pw;
      mark.h = ph;
      marks.push_back(mark);
      JV item(JV::object_tag);
      item["id"] = JV(id);
      item["path"] = JV(element.path);
      item["type"] = JV(element.type);
      if (!element.text.empty())
        item["text"] = JV(element.text);
      JV position(JV::object_tag);
      position["x"] = JV(px);
      position["y"] = JV(py);
      JV size(JV::object_tag);
      size["x"] = JV(pw);
      size["y"] = JV(ph);
      item["position"] = std::move(position);
      item["size"] = std::move(size);
      annotated_elements.PushBack(std::move(item));
      id++;
    }
    editor_ui_ops::draw_annotations(image, marks);
  }

  JV node_elements(JV::array_tag);
  bool node_truncated = false;
  if (!request.annotate_nodes.empty()) {
    godot::Viewport *viewport = root;
    godot::Camera3D *camera = viewport ? viewport->get_camera_3d() : nullptr;
    const double scale_x =
        cropped_width > 0 ? static_cast<double>(final_width) / cropped_width
                          : 1.0;
    const double scale_y =
        cropped_height > 0 ? static_cast<double>(final_height) / cropped_height
                           : 1.0;
    const double offset_x = static_cast<double>(applied_region_x);
    const double offset_y = static_cast<double>(applied_region_y);
    const size_t ui_mark_count =
        request.annotate ? annotated_elements.GetArray().size() : 0;
    size_t node_budget = kNodeMarkBudget;
    if (ui_mark_count < kNodeMarkBudget)
      node_budget = kNodeMarkBudget - ui_mark_count;
    else
      node_budget = 0;
    std::vector<editor_ui_ops::MarkRect> node_marks;
    node_marks.reserve(request.annotate_nodes.size());
    int64_t node_id = 1;
    for (const std::string &node_path : request.annotate_nodes) {
      JV item(JV::object_tag);
      item["id"] = JV(node_id);
      item["path"] = JV(node_path);
      godot::Node *node = resolve_game_node_suffixed(root, node_path);
      if (!node) {
        item["ok"] = JV(false);
        item["error"] = JV("node not found");
        std::vector<std::string> candidates;
        collect_game_paths(tree->get_current_scene() ? tree->get_current_scene()
                                                     : root,
                           candidates, 20);
        JV arr(JV::array_tag);
        for (const std::string &c : candidates)
          arr.PushBack(JV(c));
        item["candidates"] = std::move(arr);
        node_elements.PushBack(std::move(item));
        ++node_id;
        continue;
      }
      GameNodeRect rect = game_node_viewport_rect(node, viewport, camera);
      if (!rect.ok) {
        item["ok"] = JV(false);
        item["type"] = JV(rect.type);
        item["error"] = JV(rect.error);
        node_elements.PushBack(std::move(item));
        ++node_id;
        continue;
      }
      const double px = (rect.x - offset_x) * scale_x;
      const double py = (rect.y - offset_y) * scale_y;
      const double pw = rect.w * scale_x;
      const double ph = rect.h * scale_y;
      item["ok"] = JV(true);
      item["type"] = JV(rect.type);
      item["visible"] = JV(rect.visible);
      if (rect.behind)
        item["behind"] = JV(true);
      JV position(JV::object_tag);
      position["x"] = JV(px);
      position["y"] = JV(py);
      JV size(JV::object_tag);
      size["x"] = JV(pw);
      size["y"] = JV(ph);
      item["position"] = std::move(position);
      item["size"] = std::move(size);
      node_elements.PushBack(std::move(item));
      if (rect.drawable && node_marks.size() < node_budget) {
        editor_ui_ops::MarkRect mark;
        mark.id = static_cast<int>(node_id);
        mark.x = px;
        mark.y = py;
        mark.w = pw;
        mark.h = ph;
        node_marks.push_back(mark);
      } else if (rect.drawable && node_marks.size() >= node_budget) {
        node_truncated = true;
      }
      ++node_id;
    }
    draw_blue_annotations(image, node_marks);
  }

  auto *os = godot::OS::get_singleton();
  const std::string cache_dir =
      os ? util::to_std(os->get_cache_dir()) : std::string();
  const int64_t process_id =
      os ? static_cast<int64_t>(os->get_process_id()) : 0;
  const int64_t ticks_ms =
      godot::Time::get_singleton()
          ? static_cast<int64_t>(godot::Time::get_singleton()->get_ticks_msec())
          : 0;
  const std::string path =
      cache_dir + "/gda_capture_session" + std::to_string(process_id) + "_" +
      std::to_string(ticks_ms) + "_" + std::to_string(request_id) + ".png";
  godot::Error save_err = image->save_png(godot::String(path.c_str()));
  if (save_err != godot::OK) {
    return error_result("save_png failed (ERR code " +
                        std::to_string(static_cast<int>(save_err)) + ") at " +
                        path);
  }
  capture_ops::prune_capture_files(
      godot::OS::get_singleton()->get_cache_dir(),
      capture_ops::kCaptureKeepFiles);
  JV r(JV::object_tag);
  r["path"] = JV(path);
  r["width"] = JV(static_cast<int64_t>(final_width));
  r["height"] = JV(static_cast<int64_t>(final_height));
  const UniformColorProbe uniform_probe = probe_uniform_color(image);
  if (uniform_probe.uniform) {
    r["uniform_color"] = JV(uniform_probe.color);
    r["diagnostic"] = JV(
        "captured game viewport is a uniform color; verify the scene is "
        "rendered (this may be a legitimate solid-color scene)");
  }
  if (auto *tree_for_diag = get_scene_tree()) {
    r["node_count"] = JV(node_count::user_node_count(tree_for_diag));
    godot::Node *scene_root = tree_for_diag->get_current_scene();
    if (scene_root) {
      godot::String scene_path = scene_root->get_scene_file_path();
      if (scene_path.is_empty())
        scene_path = godot::String(scene_root->get_name());
      r["scene_root"] = JV(util::to_std(scene_path));
    } else {
      r["scene_root"] = JV("");
    }
  }
  if (has_region) {
    JV applied(JV::object_tag);
    applied["x"] = JV(static_cast<int64_t>(applied_region_x));
    applied["y"] = JV(static_cast<int64_t>(applied_region_y));
    applied["width"] = JV(static_cast<int64_t>(applied_region_w));
    applied["height"] = JV(static_cast<int64_t>(applied_region_h));
    r["region"] = std::move(applied);
  }
  if (request.annotate) {
    r["annotated"] = JV(true);
    r["elements"] = std::move(annotated_elements);
  }
  if (!request.annotate_nodes.empty()) {
    r["node_elements"] = std::move(node_elements);
    if (node_truncated)
      r["node_truncated"] = JV(true);
  }
  if (final_width != source_width || final_height != source_height) {
    r["source_width"] = JV(static_cast<int64_t>(source_width));
    r["source_height"] = JV(static_cast<int64_t>(source_height));
  }
  return bridge_ok_result(std::move(r));
}

class GameBridgeCaptureAwaiter : public godot::Node {
  GDCLASS(GameBridgeCaptureAwaiter, godot::Node)

  int64_t request_id_ = 0;
  CaptureRequest request_;
  godot::Ref<godot::Expression> when_expr_;
  uint64_t start_process_frames_ = 0;
  uint64_t start_ticks_ms_ = 0;
  int64_t frames_waited_ = 0;
  int64_t when_satisfied_frame_ = -1;
  std::string when_error_;
  bool deferred_ = false;
  bool finished_ = false;

protected:
  static void _bind_methods() {}

public:
  void setup(int64_t request_id, CaptureRequest request,
             const godot::Ref<godot::Expression> &when_expr) {
    request_id_ = request_id;
    request_ = std::move(request);
    when_expr_ = when_expr;
    set_process_mode(godot::Node::PROCESS_MODE_ALWAYS);
    set_process(true);
    auto *engine = godot::Engine::get_singleton();
    start_process_frames_ = engine ? engine->get_process_frames() : 0;
    start_ticks_ms_ = godot::Time::get_singleton()
                          ? godot::Time::get_singleton()->get_ticks_msec()
                          : 0;
  }

  void cancel() {
    if (finished_)
      return;
    finished_ = true;
    unregister_cancel_handler(request_id_);
    queue_free();
  }

  void _process(double delta) override {
    (void)delta;
    if (finished_)
      return;
    auto *engine = godot::Engine::get_singleton();
    const uint64_t current_frame =
        engine ? engine->get_process_frames() : start_process_frames_;
    if (deferred_) {
      JV body = capture_viewport_now(request_, request_id_);
      if (body.IsObject() && body.Find("error") == nullptr) {
        attach_capture_frame_fields(body, when_satisfied_frame_,
                                    static_cast<int64_t>(current_frame));
      }
      finish(std::move(body));
      return;
    }
    frames_waited_ = static_cast<int64_t>(current_frame - start_process_frames_);
    bool satisfied = frames_waited_ >= request_.after_frames;
    if (satisfied && when_expr_.is_valid()) {
      godot::Node *base = nullptr;
      if (godot::SceneTree *tree = get_scene_tree()) {
        base = tree->get_current_scene();
        if (!base)
          base = tree->get_root();
      }
      godot::Variant value = when_expr_->execute(godot::Array(), base, false);
      if (when_expr_->has_execute_failed()) {
        when_error_ = util::to_std(when_expr_->get_error_text());
        satisfied = false;
      } else {
        satisfied = value.booleanize();
      }
    }
    if (satisfied) {
      when_satisfied_frame_ = static_cast<int64_t>(current_frame);
      deferred_ = true;
      return;
    }
    const uint64_t now_ms = godot::Time::get_singleton()
                                ? godot::Time::get_singleton()->get_ticks_msec()
                                : 0;
    if (now_ms - start_ticks_ms_ >= static_cast<uint64_t>(request_.timeout_ms)) {
      std::string message =
          "capture condition not met within " +
          std::to_string(request_.timeout_ms) + " ms (" +
          std::to_string(frames_waited_) + " frames waited";
      if (request_.after_frames > 0)
        message += ", after_frames=" + std::to_string(request_.after_frames);
      if (!request_.when.empty())
        message += ", when=" + request_.when;
      if (!when_error_.empty())
        message += ", last expression error: " + when_error_;
      message += ")";
      JV body = error_result(message);
      JV details(JV::object_tag);
      details["code"] = JV("when_timeout");
      details["frames_waited"] = JV(frames_waited_);
      details["timeout_ms"] = JV(request_.timeout_ms);
      if (request_.after_frames > 0)
        details["after_frames"] = JV(request_.after_frames);
      if (!request_.when.empty())
        details["when"] = JV(request_.when);
      if (!when_error_.empty())
        details["when_error"] = JV(when_error_);
      body["structured_error"] = std::move(details);
      finish(std::move(body));
    }
  }

private:
  void finish(JV body) {
    finished_ = true;
    unregister_cancel_handler(request_id_);
    send_response(request_id_, std::move(body));
    queue_free();
  }
};

JV build_ui_click_result(const std::string &target_path,
                         const std::string &target_mouse_filter,
                         double center_x, double center_y,
                         double window_center_x, double window_center_y,
                         int64_t rounds, bool strict_hit) {
  std::string hit_path;
  bool hit_mismatch = false;
  {
    godot::Viewport *click_viewport = nullptr;
    godot::Control *target_ctrl = nullptr;
    if (godot::SceneTree *tree = get_scene_tree()) {
      if (auto *ctrl = godot::Object::cast_to<godot::Control>(
              resolve_game_node_suffixed(tree->get_root(), target_path))) {
        target_ctrl = ctrl;
        click_viewport = ctrl->get_viewport();
      }
      if (!click_viewport)
        click_viewport =
            godot::Object::cast_to<godot::Viewport>(tree->get_root());
    }
    godot::Control *hovered =
        click_viewport ? click_viewport->gui_get_hovered_control() : nullptr;
    if (hovered)
      hit_path = util::to_std(godot::String(hovered->get_path()));
    hit_mismatch =
        target_ctrl && !ui_hit_matches_target(target_ctrl, hovered);
  }
  if (strict_hit && hit_mismatch) {
    const std::string actual =
        hit_path.empty() ? std::string("no hovered control") : hit_path;
    JV body = error_result("click target not hit: expected " + target_path +
                           " but the hovered control is " + actual);
    JV details(JV::object_tag);
    details["code"] = JV("click_occluded");
    details["target_path"] = JV(target_path);
    details["hit_path"] = JV(hit_path);
    details["target_mouse_filter"] = JV(target_mouse_filter);
    details["strict_hit"] = JV(true);
    body["structured_error"] = std::move(details);
    body["hit_path"] = JV(hit_path);
    body["hit_mismatch"] = JV(true);
    body["hint"] = JV(
        "another visible Control is covering the target: run "
        "validate_game_ui_layout to list possibly_occluded controls, inspect "
        "get_game_ui_elements mouse_filter/z_index, or click the reported "
        "hit_path instead; omit strict_hit to keep the click as a warning");
    return body;
  }
  JV clicked(JV::object_tag);
  clicked["ok"] = JV(true);
  clicked["path"] = JV(target_path);
  JV position(JV::object_tag);
  position["x"] = JV(center_x);
  position["y"] = JV(center_y);
  clicked["position"] = std::move(position);
  JV viewport_position(JV::object_tag);
  viewport_position["x"] = JV(center_x);
  viewport_position["y"] = JV(center_y);
  clicked["viewport_position"] = std::move(viewport_position);
  JV window_position(JV::object_tag);
  window_position["x"] = JV(window_center_x);
  window_position["y"] = JV(window_center_y);
  clicked["window_position"] = std::move(window_position);
  clicked["clicks"] = JV(rounds);
  clicked["hit_path"] = JV(hit_path);
  clicked["hit_mismatch"] = JV(hit_mismatch);
  if (hit_mismatch) {
    const std::string actual =
        hit_path.empty() ? std::string("no hovered control") : hit_path;
    clicked["warning"] = JV(
        "click may be occluded: the viewport hovered control is " + actual +
        " instead of " + target_path +
        " — pass strict_hit=true to fail on this mismatch");
  }
  JV inner(JV::object_tag);
  inner["result"] = std::move(clicked);
  return bridge_ok_result(std::move(inner));
}

class GameBridgeUiClickAwaiter : public godot::Node {
  GDCLASS(GameBridgeUiClickAwaiter, godot::Node)

  int64_t request_id_ = 0;
  std::string target_path_;
  std::string target_mouse_filter_;
  double center_x_ = 0.0;
  double center_y_ = 0.0;
  double window_center_x_ = 0.0;
  double window_center_y_ = 0.0;
  int64_t rounds_ = 1;
  bool strict_hit_ = false;
  uint64_t start_process_frames_ = 0;
  bool finished_ = false;

 protected:
  static void _bind_methods() {}

 public:
  void setup(int64_t request_id, const std::string &target_path,
             const std::string &target_mouse_filter, double center_x,
             double center_y, double window_center_x, double window_center_y,
             int64_t rounds, bool strict_hit) {
    request_id_ = request_id;
    target_path_ = target_path;
    target_mouse_filter_ = target_mouse_filter;
    center_x_ = center_x;
    center_y_ = center_y;
    window_center_x_ = window_center_x;
    window_center_y_ = window_center_y;
    rounds_ = rounds;
    strict_hit_ = strict_hit;
    set_process_mode(godot::Node::PROCESS_MODE_ALWAYS);
    set_process(true);
    auto *engine = godot::Engine::get_singleton();
    start_process_frames_ = engine ? engine->get_process_frames() : 0;
  }

  void cancel() {
    if (finished_)
      return;
    finished_ = true;
    unregister_cancel_handler(request_id_);
    queue_free();
  }

  void _process(double delta) override {
    (void)delta;
    if (finished_)
      return;
    auto *engine = godot::Engine::get_singleton();
    const uint64_t current_frame =
        engine ? engine->get_process_frames() : start_process_frames_;
    if (current_frame - start_process_frames_ < 1)
      return;
    JV body = build_ui_click_result(target_path_, target_mouse_filter_,
                                    center_x_, center_y_, window_center_x_,
                                    window_center_y_, rounds_, strict_hit_);
    finished_ = true;
    unregister_cancel_handler(request_id_);
    body[GDA_FIELD_OK] = JV(!body.Contains("error"));
    send_response(request_id_, std::move(body));
    queue_free();
  }
};

JV op_get_output(const JV &params) {
  int64_t limit = 200;
  if (auto *l = params.Find("limit")) {
    if (l->IsInt() && l->GetInt() > 0)
      limit = l->GetInt();
  }
  JV arr(JV::array_tag);
  {
    std::lock_guard<std::mutex> lock(g_buffer_mtx);
    size_t start = (static_cast<size_t>(limit) >= g_output_buffer.size())
                       ? 0
                       : g_output_buffer.size() - static_cast<size_t>(limit);
    for (size_t i = start; i < g_output_buffer.size(); i++) {
      JV item(JV::object_tag);
      item["type"] = JV(static_cast<int64_t>(g_output_buffer[i].type));
      item["text"] = JV(g_output_buffer[i].text);
      arr.PushBack(std::move(item));
    }
  }
  return bridge_ok_result(std::move(arr));
}

constexpr int64_t MAX_TREE_NODES = 2000;

struct TreeWalkState {
  std::string out;
  int64_t count = 0;
  bool truncated = false;
};

void walk_tree(godot::Node *node, int depth, TreeWalkState &state) {
  if (state.truncated)
    return;
  if (depth > MAX_TREE_DEPTH) {
    state.out += std::string(static_cast<size_t>(depth) * 2, ' ') +
                 "(max depth " + std::to_string(MAX_TREE_DEPTH) + ")\n";
    return;
  }
  if (state.count >= MAX_TREE_NODES) {
    state.truncated = true;
    return;
  }
  state.out += std::string(static_cast<size_t>(depth) * 2, ' ') +
               util::to_std(godot::String(node->get_name())) + " (" +
               util::to_std(godot::String(node->get_class())) + ")\n";
  state.count++;
  int64_t child_count = node->get_child_count();
  for (int64_t i = 0; i < child_count; i++) {
    walk_tree(node->get_child(i), depth + 1, state);
  }
}

JV op_get_tree() {
  godot::SceneTree *tree = get_scene_tree();
  if (!tree)
    return error_result("no scene tree");
  godot::Node *root = tree->get_root();
  if (!root)
    return error_result("no root node");
  TreeWalkState state;
  walk_tree(root, 0, state);
  if (state.truncated) {
    state.out +=
        "(tree truncated at " + std::to_string(MAX_TREE_NODES) + " nodes)\n";
  }
  return bridge_ok_result(JV(state.out));
}

JV run_ui_click(const JV &click, const std::vector<UiElement> &elements,
                bool truncated, int64_t request_id) {
  if (!click.IsObject())
    return error_result("ui_elements click must be an object");
  auto *path_p = click.Find("path");
  auto *text_p = click.Find("text");
  const bool want_path =
      path_p && path_p->IsString() && !path_p->GetString().empty();
  const bool want_text =
      text_p && text_p->IsString() && !text_p->GetString().empty();
  int64_t text_index = 0;
  const bool has_text_index = click.Find("text_index") != nullptr;
  if (auto *ti_p = click.Find("text_index")) {
    if (!ti_p->IsInt() || ti_p->GetInt() < 0)
      return error_result(
          "ui_elements click text_index must be an integer >= 0");
    text_index = ti_p->GetInt();
  }
  if (!want_path && !want_text)
    return error_result("ui_elements click requires path or text (non-empty "
                        "string; path takes priority when both are given)");
  const std::string path = want_path ? path_p->GetString() : std::string();
  const UiElement *match = nullptr;
  if (!want_path) {
    const std::string text = text_p->GetString();
    const std::vector<const UiElement *> text_matches =
        find_ui_elements_by_text(elements, text);
    if (text_matches.empty()) {
      std::string message = "click target text not found: \"" + text +
                            "\" (enumerated " +
                            std::to_string(elements.size()) + " elements";
      if (truncated)
        message += ", truncated at the max_elements cap";
      message += "; candidates:";
      const size_t preview = std::min<size_t>(elements.size(), 10);
      if (preview == 0)
        message += " none";
      for (size_t i = 0; i < preview; i++)
        message += " [" + elements[i].path + " text=\"" + elements[i].text +
                   "\"]";
      if (elements.size() > preview)
        message += " ...";
      message += ")";
      return error_result(message);
    }
    if (!has_text_index && text_matches.size() > 1) {
      std::string message = "ambiguous click text: \"" + text + "\" matches " +
                            std::to_string(text_matches.size()) +
                            " visible elements; pass text_index 0.." +
                            std::to_string(text_matches.size() - 1) +
                            " or a path instead; candidates:";
      for (const UiElement *candidate : text_matches)
        message += " [" + candidate->path + " text=\"" + candidate->text +
                   "\"]";
      return error_result(message);
    }
    if (text_index >= static_cast<int64_t>(text_matches.size())) {
      std::string message = "click text_index out of range: " +
                            std::to_string(text_index) + " for text \"" +
                            text + "\" (" +
                            std::to_string(text_matches.size()) +
                            " match(es); candidates:";
      for (const UiElement *candidate : text_matches)
        message += " [" + candidate->path + " text=\"" + candidate->text +
                   "\"]";
      message += ")";
      return error_result(message);
    }
    match = text_matches[static_cast<size_t>(text_index)];
  }
  int64_t button_index = 1;
  bool double_click = false;
  {
  button_index = 1;
  if (auto *button_p = click.Find("button_index")) {
    if (!button_p->IsInt() || button_p->GetInt() < 1 ||
        button_p->GetInt() > 3)
      return error_result(
          "ui_elements click button_index must be an integer between 1 and 3");
    button_index = button_p->GetInt();
  }
  double_click = false;
  if (auto *double_p = click.Find("double_click")) {
    if (!double_p->IsBool())
      return error_result("ui_elements click double_click must be a boolean");
    double_click = double_p->GetBool();
  }
    if (want_path) match = find_ui_element(elements, path);
  }
  bool strict_hit = false;
  if (auto *strict_p = click.Find("strict_hit")) {
    if (!strict_p->IsBool())
      return error_result("ui_elements click strict_hit must be a boolean");
    strict_hit = strict_p->GetBool();
  }
  if (want_path && !match) {
    std::string message = "click target not found: " + path +
                          " (try text/text_index for a visible-text match; enumerated " +
                          std::to_string(elements.size()) + " elements";
    if (truncated)
      message += ", truncated at the max_elements cap";
    message += "; candidates:";
    const size_t preview = std::min<size_t>(elements.size(), 10);
    if (preview == 0)
      message += " none";
    for (size_t i = 0; i < preview; i++)
      message += " " + elements[i].path;
    if (elements.size() > preview)
      message += " ...";
    message += ")";
    return error_result(message);
  }
  const double center_x = match->x + match->w * 0.5;
  const double center_y = match->y + match->h * 0.5;
  godot::Transform2D screen_transform;
  if (godot::SceneTree *tree = get_scene_tree()) {
    if (auto *ctrl = godot::Object::cast_to<godot::Control>(
            resolve_game_node_suffixed(tree->get_root(), match->path))) {
      if (godot::Viewport *viewport = ctrl->get_viewport())
        screen_transform =
            viewport->get_screen_transform() * ctrl->get_canvas_transform();
    }
  }
  const godot::Vector2 window_center = coords::viewport_rect_center_to_window(
      screen_transform, godot::Rect2(match->x, match->y, match->w, match->h));
  {
    JV motion(JV::object_tag);
    motion["type"] = JV("mouse_motion");
    JV position(JV::object_tag);
    position["x"] = JV(static_cast<double>(window_center.x));
    position["y"] = JV(static_cast<double>(window_center.y));
    motion["position"] = std::move(position);
    motion["mode"] = JV("event");
    JV injected = op_input(motion, 0);
    if (injected.Contains("error"))
      return injected;
  }
  const int rounds = double_click ? 2 : 1;
  const bool states[2] = {true, false};
  for (int round = 0; round < rounds; round++) {
    for (bool pressed : states) {
      JV press(JV::object_tag);
      press["type"] = JV("mouse_button");
      press["button_index"] = JV(button_index);
      JV position(JV::object_tag);
      position["x"] = JV(static_cast<double>(window_center.x));
      position["y"] = JV(static_cast<double>(window_center.y));
      press["position"] = std::move(position);
      press["mode"] = JV("event");
      press["pressed"] = JV(pressed);
      JV injected = op_input(press, 0);
      if (injected.Contains("error"))
        return injected;
    }
  }
  godot::SceneTree *tree = get_scene_tree();
  if (!tree || !tree->get_root()) {
    return build_ui_click_result(match->path, match->mouse_filter, center_x,
                                 center_y, static_cast<double>(window_center.x),
                                 static_cast<double>(window_center.y), rounds,
                                 strict_hit);
  }
  GameBridgeUiClickAwaiter *awaiter = memnew(GameBridgeUiClickAwaiter);
  awaiter->setup(request_id, match->path, match->mouse_filter, center_x,
                 center_y, static_cast<double>(window_center.x),
                 static_cast<double>(window_center.y), rounds, strict_hit);
  tree->get_root()->add_child(awaiter);
  register_cancel_handler(request_id, [awaiter] { awaiter->cancel(); });
  return JV();
}

JV op_ui_elements_impl(const JV &params, int64_t request_id) {
  int64_t max_elements = GDA_UI_ELEMENTS_DEFAULT;
  if (auto *m = params.Find("max_elements")) {
    if (m->IsInt() && m->GetInt() > 0)
      max_elements = m->GetInt();
  }
  if (max_elements > GDA_UI_ELEMENTS_MAX)
    max_elements = GDA_UI_ELEMENTS_MAX;
  UiElementFilter filter;
  if (auto *filter_p = params.Find("filter"); filter_p && filter_p->IsString()) {
    const std::string filter_text = filter_p->GetString();
    filter.has_filter = !filter_text.empty();
    filter.filter_lower = util::ascii_lowercase(filter_text);
  }
  if (auto *types_p = params.Find("types"); types_p && types_p->IsArray()) {
    for (const auto &item : types_p->GetArray()) {
      if (item.IsString() && !item.GetString().empty())
        filter.types.push_back(item.GetString());
    }
  }
  if (auto *visible_p = params.Find("visible_only");
      visible_p && visible_p->IsBool())
    filter.visible_only = visible_p->GetBool();
  godot::SceneTree *tree = get_scene_tree();
  if (!tree)
    return error_result("no scene tree");
  godot::Node *root = tree->get_root();
  if (!root)
    return error_result("no root node");
  bool truncated = false;
  const std::vector<UiElement> elements =
      collect_ui_elements(root, max_elements, filter, truncated);
  if (auto *click_p = params.Find("click"))
    return run_ui_click(*click_p, elements, truncated, request_id);
  JV arr(JV::array_tag);
  for (const UiElement &element : elements) {
    JV item(JV::object_tag);
    item["path"] = JV(element.path);
    item["type"] = JV(element.type);
    item["visible"] = JV(element.visible);
    item["mouse_filter"] = JV(element.mouse_filter);
    item["z_index"] = JV(static_cast<int64_t>(element.z_index));
    if (element.has_text)
      item["text"] = JV(element.text);
    JV position(JV::object_tag);
    position["x"] = JV(element.x);
    position["y"] = JV(element.y);
    JV size(JV::object_tag);
    size["x"] = JV(element.w);
    size["y"] = JV(element.h);
    JV rect_json(JV::object_tag);
    rect_json["position"] = std::move(position);
    rect_json["size"] = std::move(size);
    item["global_rect"] = std::move(rect_json);
    godot::Transform2D element_transform;
    bool has_viewport = false;
    if (auto *ctrl = godot::Object::cast_to<godot::Control>(
            resolve_game_node_suffixed(root, element.path))) {
      if (godot::Viewport *viewport = ctrl->get_viewport()) {
        element_transform =
            viewport->get_screen_transform() * ctrl->get_canvas_transform();
        has_viewport = true;
      }
    }
    double window_x = element.x;
    double window_y = element.y;
    double window_w = element.w;
    double window_h = element.h;
    double window_cx = element.x + element.w * 0.5;
    double window_cy = element.y + element.h * 0.5;
    if (has_viewport) {
      const godot::Rect2 viewport_rect(element.x, element.y, element.w,
                                       element.h);
      const godot::Vector2 corner_a = coords::viewport_point_to_window(
          element_transform, viewport_rect.position);
      const godot::Vector2 corner_b = coords::viewport_point_to_window(
          element_transform,
          viewport_rect.position + godot::Vector2(viewport_rect.size.x, 0.0f));
      const godot::Vector2 corner_c = coords::viewport_point_to_window(
          element_transform,
          viewport_rect.position + godot::Vector2(0.0f, viewport_rect.size.y));
      const godot::Vector2 corner_d = coords::viewport_point_to_window(
          element_transform, viewport_rect.position + viewport_rect.size);
      const double min_x = std::min(
          std::min(static_cast<double>(corner_a.x),
                   static_cast<double>(corner_b.x)),
          std::min(static_cast<double>(corner_c.x),
                   static_cast<double>(corner_d.x)));
      const double min_y = std::min(
          std::min(static_cast<double>(corner_a.y),
                   static_cast<double>(corner_b.y)),
          std::min(static_cast<double>(corner_c.y),
                   static_cast<double>(corner_d.y)));
      const double max_x = std::max(
          std::max(static_cast<double>(corner_a.x),
                   static_cast<double>(corner_b.x)),
          std::max(static_cast<double>(corner_c.x),
                   static_cast<double>(corner_d.x)));
      const double max_y = std::max(
          std::max(static_cast<double>(corner_a.y),
                   static_cast<double>(corner_b.y)),
          std::max(static_cast<double>(corner_c.y),
                   static_cast<double>(corner_d.y)));
      window_x = min_x;
      window_y = min_y;
      window_w = max_x - min_x;
      window_h = max_y - min_y;
      const godot::Vector2 window_center =
          coords::viewport_rect_center_to_window(element_transform,
                                                 viewport_rect);
      window_cx = static_cast<double>(window_center.x);
      window_cy = static_cast<double>(window_center.y);
    }
    JV window_position(JV::object_tag);
    window_position["x"] = JV(window_x);
    window_position["y"] = JV(window_y);
    JV window_size(JV::object_tag);
    window_size["x"] = JV(window_w);
    window_size["y"] = JV(window_h);
    JV window_rect(JV::object_tag);
    window_rect["position"] = std::move(window_position);
    window_rect["size"] = std::move(window_size);
    item["window_rect"] = std::move(window_rect);
    JV window_center_json(JV::object_tag);
    window_center_json["x"] = JV(window_cx);
    window_center_json["y"] = JV(window_cy);
    item["window_center"] = std::move(window_center_json);
    item["window_approx"] = JV(has_viewport);
    arr.PushBack(std::move(item));
  }
  JV r(JV::object_tag);
  r["elements"] = std::move(arr);
  r["count"] = JV(static_cast<int64_t>(elements.size()));
  r["truncated"] = JV(truncated);
  return bridge_ok_result(std::move(r));
}

JV op_ui_elements(const JV &params) {
  return op_ui_elements_impl(params, 0);
}

godot::SceneTree *g_ready_tree = nullptr;

namespace {

bool node_has_csharp_bridge(godot::Node *node) {
  if (node == nullptr)
    return false;
  if (node->get_name() == godot::StringName("__gda_runtime") &&
      node->has_meta("bridge") &&
      node->get_meta("bridge").get_type() != godot::Variant::NIL) {
    return true;
  }
  for (int64_t i = 0; i < node->get_child_count(); ++i) {
    if (node_has_csharp_bridge(node->get_child(i)))
      return true;
  }
  return false;
}

bool csharp_bridge_present() {
  auto *engine = godot::Engine::get_singleton();
  if (engine == nullptr)
    return false;
  auto *tree = godot::Object::cast_to<godot::SceneTree>(engine->get_main_loop());
  if (tree == nullptr)
    return false;
  return node_has_csharp_bridge(tree->get_root());
}

bool csharp_supported() {
  auto *cdbs = godot::ClassDBSingleton::get_singleton();
  return cdbs != nullptr &&
         cdbs->class_exists(godot::StringName("CSharpScript"));
}

} // namespace

void send_ready_message(bool scene_ready) {
  auto *dbg = godot::EngineDebugger::get_singleton();
  if (dbg == nullptr) {
    return;
  }
  JV body(JV::object_tag);
  body[GDA_FIELD_READY] = JV(true);
  body[GDA_FIELD_SCENE_READY] = JV(scene_ready);
  body["csharp_supported"] = JV(csharp_supported());
  body["csharp_bridge"] =
      JV(csharp_bridge_present() ? std::string("present") : std::string("missing"));
  append_activity_fields(body);
  godot::Array payload;
  payload.push_back(godot::String(body.Dump().c_str()));
  dbg->send_message(gda_string(GDA_MSG_READY), payload);
}

constexpr size_t GDA_MAX_TWEENS = 256;

std::unordered_map<int64_t, godot::Ref<godot::Tween>> &game_tweens() {
  static std::unordered_map<int64_t, godot::Ref<godot::Tween>> store;
  return store;
}

void sweep_finished_tweens() {
  auto &store = game_tweens();
  for (auto it = store.begin(); it != store.end();) {
    if (!it->second.is_valid() || !it->second->is_running())
      it = store.erase(it);
    else
      ++it;
  }
}

bool tween_number(const JV &params, const char *key, double &out) {
  const JV *value = params.Find(key);
  if (!value || !value->IsNumber())
    return false;
  out = util::json_number(value, 0.0);
  return true;
}

bool tween_property_is_indexed(const std::string &property) {
  return property.find(':') != std::string::npos;
}

bool tween_property_path_valid(const std::string &property, std::string &error) {
  if (property.empty() || property.front() == ':' || property.back() == ':' ||
      property.find("::") != std::string::npos ||
      property.find('/') != std::string::npos) {
    error = "invalid property path: " + property;
    return false;
  }
  return true;
}

bool tween_property_type_hint(godot::Node *node, const std::string &property,
                              std::string &hint, std::string &error) {
  if (!tween_property_path_valid(property, error))
    return false;
  godot::Variant current;
  if (tween_property_is_indexed(property)) {
    current = node->get_indexed(godot::NodePath(godot::String(property.c_str())));
  } else {
    current = node->get(godot::StringName(property.c_str()));
  }
  if (current.get_type() == godot::Variant::NIL) {
    error = "cannot infer property type from '" + property + "' on node";
    return false;
  }
  hint = util::to_std(godot::Variant::get_type_name(current.get_type()));
  return true;
}

JV op_tween_create(const JV &params) {
  const JV *kind_p = params.Find("kind");
  const std::string kind =
      (kind_p && kind_p->IsString()) ? kind_p->GetString() : std::string("property");
  if (kind != "property" && kind != "method" && kind != "callback" &&
      kind != "interval")
    return error_result("invalid tween kind: " + kind);
  const bool needs_node = kind != "interval";
  const JV *path_p = params.Find("node_path");
  if (needs_node &&
      (!path_p || !path_p->IsString() || path_p->GetString().empty()))
    return error_result("missing required parameter: node_path");
  godot::Node *node = nullptr;
  godot::SceneTree *tree = nullptr;
  if (needs_node) {
    node = resolve_node(path_p->GetString());
    if (!node)
      return error_result("node not found: " + path_p->GetString());
    tree = node->get_tree();
    if (!tree)
      return error_result("no scene tree for node " + path_p->GetString());
  } else {
    tree = godot::SceneTree::get_singleton();
    if (!tree)
      return error_result("no scene tree available for tween interval");
  }

  const JV *prop_p = nullptr;
  const JV *target_p = nullptr;
  const JV *method_p = nullptr;
  const JV *from_p = nullptr;
  const JV *to_p = nullptr;
  double duration = 0.0;
  std::string property_hint;
  std::string method;
  std::string validation_error;
  if (kind == "property") {
    prop_p = params.Find("property");
    if (!prop_p || !prop_p->IsString() || prop_p->GetString().empty())
      return error_result("missing required parameter: property");
    target_p = params.Find("target_value");
    if (!target_p)
      return error_result("missing required parameter: target_value");
    if (!tween_number(params, "duration", duration) || duration <= 0.0)
      return error_result("missing required parameter: duration");
    if (!tween_property_type_hint(node, prop_p->GetString(), property_hint,
                                  validation_error))
      return error_result(validation_error);
  } else if (kind == "method" || kind == "callback") {
    method_p = params.Find("method");
    if (!method_p || !method_p->IsString() || method_p->GetString().empty())
      return error_result("missing required parameter: method");
    method = method_p->GetString();
    if (!node->has_method(godot::StringName(method.c_str())))
      return error_result("method not found on the target node: " + method);
    if (kind == "method") {
      from_p = params.Find("from");
      to_p = params.Find("to");
      if (!from_p || !to_p || !tween_number(params, "duration", duration) ||
          duration <= 0.0)
        return error_result("missing required parameters: from/to/duration");
    }
  } else {
    if (!tween_number(params, "duration", duration) || duration <= 0.0)
      return error_result("missing required parameter: duration");
  }

  JV inner(JV::object_tag);
  inner["kind"] = JV(kind);
  if (path_p) {
    inner["path"] = *path_p;
  }

  godot::Ref<godot::Tween> tween = tree->create_tween();
  if (!tween.is_valid())
    return error_result("SceneTree::create_tween returned null");
  auto fail = [&tween](const std::string &message) {
    if (tween.is_valid())
      tween->kill();
    return error_result(message);
  };
  if (const JV *trans = params.Find("trans"))
    tween->set_trans(
        static_cast<godot::Tween::TransitionType>(trans->GetInt()));
  if (const JV *ease = params.Find("ease"))
    tween->set_ease(static_cast<godot::Tween::EaseType>(ease->GetInt()));
  if (const JV *loops = params.Find("loops"))
    tween->set_loops(static_cast<int>(loops->GetInt()));
  const JV *parallel = params.Find("parallel");
  tween->set_parallel(parallel && parallel->IsBool() && parallel->GetBool());

  if (kind == "property") {
    godot::Variant final_value =
        VariantJson::deserialize(*target_p, property_hint);
    godot::Ref<godot::PropertyTweener> tweener = tween->tween_property(
        node, godot::NodePath(godot::String(prop_p->GetString().c_str())),
        final_value, duration);
    if (!tweener.is_valid())
      return fail("tween_property rejected property '" +
                  prop_p->GetString() + "'");
    inner["property"] = *prop_p;
  } else if (kind == "method") {
    tween->tween_method(
        godot::Callable(node, godot::StringName(method.c_str())),
        VariantJson::deserialize(*from_p), VariantJson::deserialize(*to_p),
        duration);
    inner["method"] = *method_p;
  } else if (kind == "callback") {
    godot::Callable callable(node, godot::StringName(method.c_str()));
    if (const JV *args_p = params.Find("callback_args")) {
      if (args_p->IsArray()) {
        godot::Array bound;
        for (const auto &item : args_p->GetArray())
          bound.push_back(VariantJson::deserialize(item));
        callable = callable.bindv(bound);
      }
    }
    tween->tween_callback(callable);
    inner["method"] = *method_p;
  } else {
    tween->tween_interval(duration);
  }

  sweep_finished_tweens();
  if (!runtime_budget::tween_capacity_available(game_tweens().size(),
                                                 GDA_MAX_TWEENS))
    return fail("tween registry is full (maximum " +
                std::to_string(GDA_MAX_TWEENS) + " live tweens)");
  const int64_t tween_id = tween->get_instance_id();
  game_tweens()[tween_id] = tween;
  inner["tween_id"] = JV(tween_id);
  inner["running"] = JV(tween->is_running());
  return bridge_ok_result(std::move(inner));
}

JV op_tween_control(const JV &params) {
  const JV *id_p = params.Find("tween_id");
  if (!id_p || !id_p->IsInt())
    return error_result("missing required parameter: tween_id");
  const JV *action_p = params.Find("action");
  if (!action_p || !action_p->IsString())
    return error_result("missing required parameter: action");
  const std::string action = action_p->GetString();
  auto &store = game_tweens();
  auto it = store.find(id_p->GetInt());
  if (it == store.end() || !it->second.is_valid())
    return error_result("tween not found: " + std::to_string(id_p->GetInt()));
  godot::Ref<godot::Tween> tween = it->second;
  if (action == "play") {
    tween->play();
  } else if (action == "pause") {
    tween->pause();
  } else if (action == "stop") {
    tween->stop();
  } else if (action == "kill") {
    tween->kill();
    store.erase(it);
  } else {
    return error_result("invalid action: expected play|pause|stop|kill");
  }
  JV inner(JV::object_tag);
  inner["tween_id"] = *id_p;
  inner["action"] = *action_p;
  inner["running"] = JV(tween.is_valid() && tween->is_running());
  return bridge_ok_result(std::move(inner));
}

JV op_tween_list(const JV &params) {
  (void)params;
  JV items(JV::array_tag);
  sweep_finished_tweens();
  auto &store = game_tweens();
  for (auto it = store.begin(); it != store.end();) {
    if (!it->second.is_valid()) {
      it = store.erase(it);
      continue;
    }
    JV item(JV::object_tag);
    item["tween_id"] = JV(it->first);
    item["running"] = JV(it->second->is_running());
    items.PushBack(std::move(item));
    ++it;
  }
  JV inner(JV::object_tag);
  inner["tweens"] = std::move(items);
  inner["count"] = JV(static_cast<int64_t>(store.size()));
  return bridge_ok_result(std::move(inner));
}

class GameBridgeListener : public godot::RefCounted {
  GDCLASS(GameBridgeListener, godot::RefCounted)

protected:
  static void _bind_methods() {
    godot::ClassDB::bind_method(godot::D_METHOD("on_gda_message"),
                                &GameBridgeListener::on_gda_message);
    godot::ClassDB::bind_method(godot::D_METHOD("on_process_frame"),
                                &GameBridgeListener::on_process_frame);
  }

public:
  bool scene_ready_sent_ = false;

  void on_process_frame() {
    godot_autopilot::game_monitor::ensure_connected();
    if (scene_ready_sent_ || g_ready_tree == nullptr) {
      return;
    }
    if (g_ready_tree->get_current_scene() == nullptr) {
      return;
    }
    scene_ready_sent_ = true;
    send_ready_message(true);
    g_ready_tree->disconnect(
        "process_frame",
        godot::Callable(this, godot::StringName("on_process_frame")));
    g_ready_tree = nullptr;
  }

  bool on_gda_message(const godot::String &p_message,
                      const godot::Array &p_data) {
    if (p_message == gda_string(GDA_MSG_HELLO)) {
      godot_autopilot::game_monitor::ensure_connected();
      bool scene_ready = false;
      godot::SceneTree *tree = nullptr;
      if (auto *engine = godot::Engine::get_singleton()) {
        tree = godot::Object::cast_to<godot::SceneTree>(engine->get_main_loop());
        if (tree != nullptr) {
          scene_ready = tree->get_current_scene() != nullptr;
        }
      }
      if (!scene_ready && tree != nullptr && g_ready_tree == nullptr &&
          !scene_ready_sent_) {
        g_ready_tree = tree;
        tree->connect(
            "process_frame",
            godot::Callable(this, godot::StringName("on_process_frame")));
      }
      send_ready_message(scene_ready);
      return true;
    }
    godot_autopilot::game_monitor::ensure_connected();
    g_last_activity_ms = godot::Time::get_singleton()
                             ? godot::Time::get_singleton()->get_ticks_msec()
                             : 0;
    if (p_data.size() < 1)
      return true;
    std::string req_str = util::to_std(godot::String(p_data[0]));
    JV request(JV::object_tag);
    if (!util::try_parse_json(req_str, request) || !request.IsObject()) {
      push_game_error("game_bridge.cpp", "on_gda_message", 0,
                      "malformed gda request", req_str.substr(0, 200), false,
                      {});
      push_game_output("malformed gda request: " + req_str.substr(0, 200), 1);
      return true;
    }

    int64_t request_id = 0;
    if (auto *rid = request.Find(GDA_FIELD_REQUEST_ID)) {
      if (rid->IsInt())
        request_id = rid->GetInt();
    }
    std::string op;
    if (auto *op_p = request.Find(GDA_FIELD_OP)) {
      if (op_p->IsString())
        op = op_p->GetString();
    }
    bool is_cancel = false;
    if (auto *cancel_p = request.Find(GDA_FIELD_IS_CANCEL)) {
      if (cancel_p->IsBool())
        is_cancel = cancel_p->GetBool();
    }
    record_response_binding(request_id, op, is_cancel);

    JV params(JV::object_tag);
    if (auto *params_p = request.Find(GDA_FIELD_PARAMS)) {
      if (params_p->IsObject())
        params = *params_p;
    }

    JV body;
    if (op == GDA_OP_STATUS) {
      body = op_status();
    } else if (op == GDA_OP_PING) {
      body = op_ping();
    } else if (op == GDA_OP_CANCEL) {
      body = op_cancel(params);
    } else if (op == GDA_OP_EVAL || op == GDA_OP_INPUT ||
               op == GDA_OP_INPUT_WAIT || op == GDA_OP_INPUT_SEQUENCE) {
      if (op == GDA_OP_EVAL) {
        body = op_eval(params, request_id);
      } else if (op == GDA_OP_INPUT) {
        body = op_input(params, request_id);
      } else if (op == GDA_OP_INPUT_WAIT) {
        body = op_input_wait(params, request_id);
      } else {
        body = op_input_sequence(params, request_id);
      }
    } else if (op == GDA_OP_INPUT_STATUS) {
      body = op_input_status(params);
    } else if (op == GDA_OP_UI_ELEMENTS) {
      body = op_ui_elements_impl(params, request_id);
    } else if (op == GDA_OP_CAPTURE) {
      body = op_capture(params, request_id);
    } else if (op == GDA_OP_EVAL_ASSERT) {
      body = op_eval_with_assert(params, request_id);
    } else if (op == GDA_OP_SAMPLE) {
      body = op_sample_property(params, request_id);
    } else if (op == GDA_OP_COLLECT_EVIDENCE) {
      body = op_collect_evidence(params, request_id);
    } else if (op == GDA_OP_VALIDATE_UI_LAYOUT) {
      body = op_validate_ui_layout(params);
    } else if (op == GDA_OP_GET_ERRORS) {
      body = op_get_errors(params);
    } else if (op == GDA_OP_GET_OUTPUT) {
      body = op_get_output(params);
    } else if (op == GDA_OP_GET_TREE) {
      body = op_get_tree();
    } else if (op == GDA_OP_SCENE_TREE) {
      body = op_scene_tree(params);
    } else if (op == GDA_OP_TWEEN_CREATE) {
      body = op_tween_create(params);
    } else if (op == GDA_OP_TWEEN_CONTROL) {
      body = op_tween_control(params);
    } else if (op == GDA_OP_TWEEN_LIST) {
      body = op_tween_list(params);
    } else {
      body = error_result("unknown op: " + op);
    }

    if (body.Contains("error")) {
      std::string err_text = body["error"].GetString();
      push_game_error("game_bridge.cpp", "on_gda_message", 0,
                      "op '" + op + "' failed: " + err_text, "", false, {});
      push_game_output("op " + op + " error: " + err_text, 1);
    }

    if (!body.IsNull()) {
      body[GDA_FIELD_OK] = JV(!body.Contains("error"));
      send_response(request_id, std::move(body));
    }
    return true;
  }
};

godot::Ref<GameBridgeListener> g_listener;
godot::Ref<GameBridgeLogger> g_logger;
bool g_registered = false;

} // namespace

JV op_scene_tree(const JV &params) {
  auto *action_p = params.Find("action");
  if (!action_p || !action_p->IsString()) {
    return error_result(
        "scene_tree requires action (string); supported actions: set_pause, "
        "is_paused, reload_current_scene, set_debug_collisions_hint, "
        "call_group, notify_group, get_nodes_in_group, create_timer");
  }
  const std::string action = action_p->GetString();
  godot::SceneTree *tree = get_scene_tree();
  if (!tree)
    return error_result("no scene tree");

  if (action == "set_pause") {
    auto *paused_p = params.Find("paused");
    if (!paused_p || !paused_p->IsBool())
      return error_result("set_pause requires paused (boolean)");
    tree->set_pause(paused_p->GetBool());
    JV r(JV::object_tag);
    r["result"] = JV(true);
    r["paused"] = JV(tree->is_paused());
    return r;
  }

  if (action == "is_paused") {
    JV r(JV::object_tag);
    r["result"] = JV(tree->is_paused());
    return r;
  }

  if (action == "reload_current_scene") {
    JV r(JV::object_tag);
    r["result"] = JV(static_cast<int64_t>(tree->reload_current_scene()));
    return r;
  }

  if (action == "set_debug_collisions_hint") {
    auto *enabled_p = params.Find("enabled");
    if (!enabled_p || !enabled_p->IsBool())
      return error_result(
          "set_debug_collisions_hint requires enabled (boolean)");
    const bool enabled = enabled_p->GetBool();
    tree->set_debug_collisions_hint(enabled);
    JV r(JV::object_tag);
    r["result"] = JV("ok");
    r["enabled"] = JV(enabled);
    return r;
  }

  if (action == "call_group") {
    auto *group_p = params.Find("group_name");
    if (!group_p || !group_p->IsString() || group_p->GetString().empty())
      return error_result("call_group requires group_name (non-empty string)");
    auto *method_p = params.Find("method");
    if (!method_p || !method_p->IsString() || method_p->GetString().empty())
      return error_result("call_group requires method (non-empty string)");
    auto *arguments_p = params.Find("arguments");
    if (arguments_p && !arguments_p->IsArray())
      return error_result("call_group arguments must be an array");
    const godot::StringName group_name(group_p->GetString().c_str());
    const godot::StringName method(method_p->GetString().c_str());
    if (arguments_p) {
      godot::Array call_arguments;
      for (const auto &item : arguments_p->GetArray())
        call_arguments.push_back(VariantJson::deserialize(item));
      tree->call_group(group_name, method, call_arguments);
    } else {
      tree->call_group(group_name, method);
    }
    JV r(JV::object_tag);
    r["result"] = JV("ok");
    return r;
  }

  if (action == "notify_group") {
    auto *group_p = params.Find("group_name");
    if (!group_p || !group_p->IsString() || group_p->GetString().empty())
      return error_result("notify_group requires group_name (non-empty string)");
    auto *notification_p = params.Find("notification");
    if (!notification_p || !notification_p->IsInt())
      return error_result("notify_group requires notification (integer)");
    tree->notify_group(godot::StringName(group_p->GetString().c_str()),
                       static_cast<int32_t>(notification_p->GetInt()));
    JV r(JV::object_tag);
    r["result"] = JV("ok");
    return r;
  }

  if (action == "get_nodes_in_group") {
    auto *group_p = params.Find("group_name");
    if (!group_p || !group_p->IsString() || group_p->GetString().empty())
      return error_result(
          "get_nodes_in_group requires group_name (non-empty string)");
    const godot::TypedArray<godot::Node> nodes = tree->get_nodes_in_group(
        godot::StringName(group_p->GetString().c_str()));
    JV paths(JV::array_tag);
    for (int64_t i = 0; i < nodes.size(); i++) {
      auto *node = godot::Object::cast_to<godot::Node>(nodes[i]);
      if (!node)
        continue;
      paths.PushBack(JV(util::to_std(godot::String(node->get_path()))));
    }
    JV r(JV::object_tag);
    r["result"] = std::move(paths);
    return r;
  }

  if (action == "create_timer") {
    auto *delay_p = params.Find("delay_sec");
    if (!delay_p || !delay_p->IsNumber())
      return error_result("create_timer requires delay_sec (number)");
    const double delay = delay_p->IsDouble()
                             ? delay_p->GetDouble()
                             : static_cast<double>(delay_p->GetInt());
    bool process_always = true;
    if (auto *always_p = params.Find("process_always")) {
      if (!always_p->IsBool())
        return error_result("create_timer process_always must be a boolean");
      process_always = always_p->GetBool();
    }
    bool process_in_physics = false;
    if (auto *physics_p = params.Find("process_in_physics")) {
      if (!physics_p->IsBool())
        return error_result("create_timer process_in_physics must be a boolean");
      process_in_physics = physics_p->GetBool();
    }
    godot::Ref<godot::SceneTreeTimer> timer =
        tree->create_timer(delay, process_always, process_in_physics);
    if (timer.is_null())
      return error_result("failed to create timer");
    JV r(JV::object_tag);
    r["result"] = JV("ok");
    r["note"] = JV(
        "the SceneTreeTimer was created in the game process; its object "
        "reference cannot be returned across processes — observe its effect "
        "in the game (await or timeout callback) instead of holding a "
        "reference");
    return r;
  }

  return error_result("unknown scene_tree action '" + action +
                      "'; supported: set_pause, is_paused, "
                      "reload_current_scene, set_debug_collisions_hint, "
                      "call_group, notify_group, get_nodes_in_group, "
                      "create_timer");
}

JV op_capture(const JV &params, int64_t request_id) {
  CaptureRequest request;
  if (JV error = parse_capture_request(params, &request); !error.IsNull())
    return error;

  if (request.after_frames <= 0 && request.when.empty())
    return capture_viewport_now(request, request_id);

  godot::SceneTree *tree = get_scene_tree();
  if (!tree)
    return error_result("no scene tree");
  if (!tree->get_root())
    return error_result("no root window");

  godot::Ref<godot::Expression> when_expr;
  if (!request.when.empty()) {
    when_expr.instantiate();
    godot::Error parse_err =
        when_expr->parse(godot::String(request.when.c_str()));
    if (parse_err != godot::OK) {
      const std::string text = util::to_std(when_expr->get_error_text());
      JV body = error_result("invalid when expression: " + text +
                             " (expression: " + request.when + ")");
      JV details(JV::object_tag);
      details["code"] = JV("when_parse_error");
      details["when"] = JV(request.when);
      details["expression_error"] = JV(text);
      body["structured_error"] = std::move(details);
      return body;
    }
  }

  GameBridgeCaptureAwaiter *awaiter = memnew(GameBridgeCaptureAwaiter);
  awaiter->setup(request_id, request, when_expr);
  tree->get_root()->add_child(awaiter);
  register_cancel_handler(request_id, [awaiter] { awaiter->cancel(); });
  return JV();
}

namespace {

JV error_entry_json(const GameErrorEntry &e) {
  JV item(JV::object_tag);
  char time_buf[16];
  snprintf(time_buf, sizeof(time_buf), "%02d:%02d:%02d.%03d", e.hr, e.min,
           e.sec, e.msec);
  item["time"] = JV(std::string(time_buf));
  item["file"] = JV(e.file);
  item["func"] = JV(e.func);
  item["line"] = JV(static_cast<int64_t>(e.line));
  item["error"] = JV(e.error);
  item["descr"] = JV(e.descr);
  item["is_warning"] = JV(e.is_warning);
  item["seq"] = JV(static_cast<int64_t>(e.seq));
  JV stack(JV::array_tag);
  for (const std::string &f : e.stack)
    stack.PushBack(JV(f));
  item["stack"] = std::move(stack);
  return item;
}

JV collect_errors_grouped(int64_t group_limit, int64_t since_seq,
                          bool has_since_seq) {
  struct Group {
    size_t count = 0;
    size_t first_index = 0;
    size_t last_index = 0;
    size_t sample = 0;
  };
  std::unordered_map<std::string, size_t> index_by_key;
  std::vector<Group> groups;
  std::vector<GameErrorEntry> snapshot;
  int64_t current = 0;
  {
    std::lock_guard<std::mutex> lock(g_buffer_mtx);
    current = static_cast<int64_t>(g_error_seq);
    if (has_since_seq) {
      for (const GameErrorEntry &e : g_error_buffer) {
        if (error_cursor::error_seq_after(static_cast<int64_t>(e.seq),
                                          since_seq)) {
          snapshot.push_back(e);
        }
      }
    } else {
      snapshot = g_error_buffer;
    }
  }
  for (size_t i = 0; i < snapshot.size(); i++) {
    const GameErrorEntry &e = snapshot[i];
    const std::string key = e.file + "\n" + e.func + "\n" +
                            std::to_string(e.line) + "\n" + e.error;
    auto it = index_by_key.find(key);
    if (it == index_by_key.end()) {
      Group group;
      group.count = 1;
      group.first_index = i;
      group.last_index = i;
      group.sample = i;
      index_by_key.emplace(key, groups.size());
      groups.push_back(group);
    } else {
      Group &group = groups[it->second];
      group.count++;
      group.last_index = i;
    }
  }
  std::vector<size_t> order(groups.size());
  for (size_t i = 0; i < order.size(); i++)
    order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    return groups[a].count > groups[b].count;
  });
  if (group_limit >= 0 &&
      static_cast<size_t>(group_limit) < order.size())
    order.resize(static_cast<size_t>(group_limit));
  JV arr(JV::array_tag);
  int64_t max_returned = 0;
  for (size_t gi : order) {
    const GameErrorEntry &sample = snapshot[groups[gi].sample];
    const GameErrorEntry &first = snapshot[groups[gi].first_index];
    const GameErrorEntry &last = snapshot[groups[gi].last_index];
    JV item(JV::object_tag);
    item["count"] = JV(static_cast<int64_t>(groups[gi].count));
    char first_buf[16];
    snprintf(first_buf, sizeof(first_buf), "%02d:%02d:%02d.%03d", first.hr,
             first.min, first.sec, first.msec);
    item["first_time"] = JV(std::string(first_buf));
    char last_buf[16];
    snprintf(last_buf, sizeof(last_buf), "%02d:%02d:%02d.%03d", last.hr,
             last.min, last.sec, last.msec);
    item["last_time"] = JV(std::string(last_buf));
    item["file"] = JV(sample.file);
    item["func"] = JV(sample.func);
    item["line"] = JV(static_cast<int64_t>(sample.line));
    item["error"] = JV(sample.error);
    item["descr"] = JV(sample.descr);
    item["is_warning"] = JV(sample.is_warning);
    const int64_t group_last_seq = static_cast<int64_t>(last.seq);
    item["last_seq"] = JV(group_last_seq);
    if (group_last_seq > max_returned)
      max_returned = group_last_seq;
    JV stack(JV::array_tag);
    for (size_t j = 0; j < sample.stack.size() && j < 8; j++)
      stack.PushBack(JV(sample.stack[j]));
    item["stack"] = std::move(stack);
    arr.PushBack(std::move(item));
  }
  JV r(JV::object_tag);
  r["grouped"] = JV(true);
  r["groups"] = std::move(arr);
  r["total_errors"] = JV(static_cast<int64_t>(snapshot.size()));
  r["total_groups"] = JV(static_cast<int64_t>(groups.size()));
  r["next_seq"] = JV(error_cursor::next_error_seq(max_returned, current));
  return bridge_ok_result(std::move(r));
}

} // namespace

JV op_get_errors(const JV &params) {
  int64_t limit = 50;
  if (auto *l = params.Find("limit")) {
    if (l->IsInt() && l->GetInt() > 0)
      limit = l->GetInt();
  }
  bool grouped = false;
  if (auto *g = params.Find("group")) {
    if (!g->IsBool())
      return error_result("get_errors group must be a boolean");
    grouped = g->GetBool();
  }
  int64_t since_seq = 0;
  bool has_since_seq = false;
  if (auto *s = params.Find("since_seq")) {
    if (!s->IsInt())
      return error_result("get_errors since_seq must be an integer");
    since_seq = s->GetInt();
    if (since_seq < 0)
      return error_result(
          "get_errors since_seq must be a non-negative integer");
    has_since_seq = true;
  }
  if (grouped)
    return collect_errors_grouped(limit, since_seq, has_since_seq);
  JV arr(JV::array_tag);
  int64_t max_returned = 0;
  int64_t current = 0;
  {
    std::lock_guard<std::mutex> lock(g_buffer_mtx);
    current = static_cast<int64_t>(g_error_seq);
    if (has_since_seq) {
      for (const GameErrorEntry &e : g_error_buffer) {
        if (!error_cursor::error_seq_after(static_cast<int64_t>(e.seq),
                                           since_seq)) {
          continue;
        }
        arr.PushBack(error_entry_json(e));
        max_returned = static_cast<int64_t>(e.seq);
        if (static_cast<int64_t>(arr.Size()) >= limit)
          break;
      }
    } else {
      size_t start = (static_cast<size_t>(limit) >= g_error_buffer.size())
                         ? 0
                         : g_error_buffer.size() - static_cast<size_t>(limit);
      for (size_t i = start; i < g_error_buffer.size(); i++) {
        const GameErrorEntry &e = g_error_buffer[i];
        arr.PushBack(error_entry_json(e));
        max_returned = static_cast<int64_t>(e.seq);
      }
    }
  }
  JV body = bridge_ok_result(std::move(arr));
  body["next_seq"] = JV(error_cursor::next_error_seq(max_returned, current));
  return body;
}

JV op_get_errors_grouped(int64_t group_limit) {
  return collect_errors_grouped(group_limit, 0, false);
}

void send_response(int64_t request_id, JV body) {
  body[GDA_FIELD_REQUEST_ID] = JV(request_id);
  {
    std::lock_guard<std::mutex> lock(g_response_binding_mtx);
    auto it = g_response_bindings.find(request_id);
    if (it != g_response_bindings.end()) {
      if (!body.Contains(GDA_FIELD_OP))
        body[GDA_FIELD_OP] = JV(it->second.op);
      if (it->second.is_cancel && !body.Contains(GDA_FIELD_IS_CANCEL))
        body[GDA_FIELD_IS_CANCEL] = JV(true);
    }
  }
  std::string serialized = body.Dump();
  if (serialized.size() > GDA_MAX_JSON_RESPONSE_BYTES) {
    body = error_result("JSON response exceeds the response limit of " +
                        std::to_string(GDA_MAX_JSON_RESPONSE_BYTES) +
                        " bytes");
    JV details(JV::object_tag);
    details["code"] = JV("response_too_large");
    details["limit_bytes"] = JV(static_cast<int64_t>(GDA_MAX_JSON_RESPONSE_BYTES));
    details["actual_bytes"] = JV(static_cast<int64_t>(serialized.size()));
    body["structured_error"] = std::move(details);
    body[GDA_FIELD_REQUEST_ID] = JV(request_id);
    serialized = body.Dump();
  }
  godot::Array payload;
  payload.push_back(godot::String::utf8(serialized.c_str()));
  if (auto *dbg = godot::EngineDebugger::get_singleton()) {
    dbg->send_message(gda_string(GDA_MSG_RESPONSE), payload);
  }
}

void register_listener() {
  if (g_registered)
    return;
  static bool class_registered = false;
  if (!class_registered) {
    godot::ClassDB::register_class<GameBridgeListener>();
    register_eval_bridge_classes();
    register_input_bridge_classes();
    register_verify_bridge_classes();
    godot::ClassDB::register_class<GameBridgeCaptureAwaiter>();
    godot::ClassDB::register_class<GameBridgeUiClickAwaiter>();
    godot::ClassDB::register_class<GameBridgeLogger>();
    class_registered = true;
  }
  if (g_listener.is_null()) {
    g_listener.instantiate();
  }
  if (g_logger.is_null()) {
    g_logger.instantiate();
  }
  if (auto *dbg = godot::EngineDebugger::get_singleton()) {
    const godot::StringName capture_name(gda_string(GDA_PREFIX));
    if (dbg->has_capture(capture_name)) {
      LogSystem::instance().log(
          LogLevel::Error, LogCategory::System,
          "game bridge: failed to register 'gda' message capture");
      return;
    }
    dbg->register_message_capture(
        capture_name,
        godot::Callable(g_listener.ptr(), godot::StringName("on_gda_message")));
    if (!dbg->has_capture(capture_name)) {
      LogSystem::instance().log(
          LogLevel::Error, LogCategory::System,
          "game bridge: failed to register 'gda' message capture");
      return;
    }
    if (auto *os = godot::OS::get_singleton()) {
      os->add_logger(g_logger);
    }
    g_registered = true;
    godot_autopilot::game_monitor::ensure_connected();

    bool scene_ready_now = false;
    godot::SceneTree *tree = nullptr;
    if (auto *main_loop = godot::Engine::get_singleton()->get_main_loop()) {
      tree = godot::Object::cast_to<godot::SceneTree>(main_loop);
      if (tree != nullptr) {
        scene_ready_now = tree->get_current_scene() != nullptr;
      }
    }
    g_listener->scene_ready_sent_ = scene_ready_now;
    send_ready_message(scene_ready_now);
    if (!scene_ready_now && tree != nullptr) {
      g_ready_tree = tree;
      tree->connect(
          "process_frame",
          godot::Callable(g_listener.ptr(),
                          godot::StringName("on_process_frame")));
    }
    LogSystem::instance().log(
        LogLevel::Info, LogCategory::System,
        std::string("game bridge ready sent (scene_ready=") +
            (scene_ready_now ? "true" : "false") + ", deferred=" +
            ((!scene_ready_now && tree != nullptr) ? "true" : "false") + ")");
    LogSystem::instance().log(
        LogLevel::Info, LogCategory::System,
        "Game bridge listener registered (gda message capture + game logger)");
  }
}

void unregister_listener() {
  if (!g_registered)
    return;
  godot_autopilot::game_monitor::stop();
  if (auto *dbg = godot::EngineDebugger::get_singleton()) {
    dbg->unregister_message_capture(godot::StringName(gda_string(GDA_PREFIX)));
  }
  if (auto *os = godot::OS::get_singleton()) {
    os->remove_logger(g_logger);
  }
  if (g_ready_tree != nullptr) {
    g_ready_tree->disconnect(
        "process_frame",
        godot::Callable(g_listener.ptr(),
                        godot::StringName("on_process_frame")));
    g_ready_tree = nullptr;
  }
  g_logger.unref();
  g_listener.unref();
  g_registered = false;
  LogSystem::instance().log(LogLevel::Info, LogCategory::System,
                            "Game bridge listener unregistered");
}

} // namespace game_bridge
} // namespace runtime
} // namespace godot_autopilot
