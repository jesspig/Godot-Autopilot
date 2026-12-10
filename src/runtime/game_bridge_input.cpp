#include "game_bridge.hpp"

#include "core/config.hpp"
#include "runtime/game_bridge_input_validation.hpp"
#include "core/editor_coords.hpp"
#include "gda_protocol.hpp"
#include "runtime/runtime_budget.hpp"
#include "tools/domains/input_map/input_map_ops.hpp"
#include "util/error_util.hpp"
#include <cctype>
#include <functional>
#include <limits>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_action.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/scene_tree_timer.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include "util/json_value.hpp"
#include <string>
#include <unordered_map>
#include <vector>

namespace godot_autopilot {
namespace runtime {
namespace game_bridge {

std::unordered_map<int64_t, std::function<void()>> g_cancel_handlers;

void register_cancel_handler(int64_t request_id,
                             std::function<void()> handler) {
  g_cancel_handlers[request_id] = std::move(handler);
}

void unregister_cancel_handler(int64_t request_id) {
  g_cancel_handlers.erase(request_id);
}

namespace {

using JV = godot_autopilot::util::JsonValue;

bool allowed_field(const std::string &name,
                  std::initializer_list<const char *> fields) {
  for (const char *field : fields)
    if (name == field)
      return true;
  return false;
}

std::string unknown_field(const JV &value,
                          std::initializer_list<const char *> fields) {
  if (!value.IsObject())
    return "<not an object>";
  for (const auto &entry : value.GetObject())
    if (!allowed_field(entry.first, fields))
      return entry.first;
  return {};
}

std::string inject_step(const JV &step);

class GameBridgeInputWatcher : public godot::Node {
  GDCLASS(GameBridgeInputWatcher, godot::Node)

  int64_t request_id_ = 0;
  godot::StringName action_;
  int state_kind_ = 0;
  double timeout_sec_ = 2.0;
  double elapsed_ = 0.0;
  uint64_t start_ticks_ = 0;
  bool finished_ = false;

protected:
  static void _bind_methods() {}

public:
  void setup(int64_t request_id, const godot::StringName &action,
             int state_kind, double timeout_sec) {
    request_id_ = request_id;
    action_ = action;
    state_kind_ = state_kind;
    timeout_sec_ = timeout_sec;
    set_process_mode(godot::Node::PROCESS_MODE_ALWAYS);
    set_physics_process(true);
    start_ticks_ = godot::Time::get_singleton()->get_ticks_msec();
  }

  void cancel() {
    if (finished_)
      return;
    finished_ = true;
    unregister_cancel_handler(request_id_);
    queue_free();
  }

  void _physics_process(double delta) override {
    (void)delta;
    if (finished_)
      return;
    elapsed_ =
        static_cast<double>(godot::Time::get_singleton()->get_ticks_msec() -
                            start_ticks_) /
        1000.0;
    auto *input = godot::Input::get_singleton();
    bool hit = false;
    if (input) {
      if (state_kind_ == 0)
        hit = input->is_action_just_pressed(action_);
      else if (state_kind_ == 1)
        hit = input->is_action_just_released(action_);
      else
        hit = input->is_action_pressed(action_);
    }
    if (hit) {
      finished_ = true;
      unregister_cancel_handler(request_id_);
      JV body(JV::object_tag);
      body["result"] = JV("matched");
      body[GDA_FIELD_MATCHED_AT_PHYSICS_FRAME] = JV(static_cast<int64_t>(
          godot::Engine::get_singleton()->get_physics_frames()));
      send_response(request_id_, std::move(body));
      queue_free();
    } else if (elapsed_ >= timeout_sec_) {
      finished_ = true;
      unregister_cancel_handler(request_id_);
      const char *state_name =
          state_kind_ == 0 ? "just_pressed"
                           : (state_kind_ == 1 ? "just_released" : "pressed");
      send_response(request_id_,
                    error_result("timeout waiting for " +
                                 std::string(state_name) + " on action " +
                                 util::to_std(godot::String(action_))));
      queue_free();
    }
  }
};

void dispatch_input_event(godot::Input *input, int type_code,
                          const godot::Key &key, int64_t button_index,
                          const godot::Vector2 &position, bool has_position,
                          bool pressed, const godot::StringName &action,
                          bool mode_api, bool flush, float factor = 1.0f) {
  if (type_code == 0) {
    godot::Ref<godot::InputEventKey> ev;
    ev.instantiate();
    ev->set_pressed(pressed);
    ev->set_keycode(key);
    ev->set_physical_keycode(key);
    input->parse_input_event(ev);
  } else if (type_code == 1) {
    godot::Ref<godot::InputEventMouseButton> ev;
    ev.instantiate();
    ev->set_pressed(pressed);
    ev->set_button_index(static_cast<godot::MouseButton>(button_index));
    ev->set_factor(factor);
    if (has_position) {
      ev->set_position(position);
      ev->set_global_position(position);
    }
    input->parse_input_event(ev);
  } else if (mode_api) {
    if (pressed)
      input->action_press(action);
    else
      input->action_release(action);
  } else {
    godot::Ref<godot::InputEventAction> ev;
    ev.instantiate();
    ev->set_action(action);
    ev->set_pressed(pressed);
    input->parse_input_event(ev);
  }
  if (flush)
    input->flush_buffered_events();
}

class GameBridgeDelayedRelease : public godot::Node {
  GDCLASS(GameBridgeDelayedRelease, godot::Node)

  int type_ = 0;
  godot::Key key_ = godot::KEY_NONE;
  int64_t button_index_ = 0;
  godot::Vector2 position_;
  bool has_position_ = false;
  godot::StringName action_;
  bool mode_api_ = false;
  bool keep_pressed_ = false;
  uint64_t start_physics_frame_ = 0;
  int64_t duration_frames_ = 0;

protected:
  static void _bind_methods() {}

public:
  void setup(int type, const godot::Key &key, int64_t button_index,
             const godot::Vector2 &position, bool has_position,
             const godot::StringName &action, bool mode_api, double delay_sec,
             bool keep_pressed) {
    type_ = type;
    key_ = key;
    button_index_ = button_index;
    position_ = position;
    has_position_ = has_position;
    action_ = action;
    mode_api_ = mode_api;
    keep_pressed_ = keep_pressed;
    godot::SceneTree *tree = get_scene_tree();
    if (!tree) {
      memdelete(this);
      return;
    }
    tree->get_root()->add_child(this);
    start_physics_frame_ = godot::Engine::get_singleton()->get_physics_frames();
    duration_frames_ = static_cast<int64_t>(
        delay_sec *
        godot::Engine::get_singleton()->get_physics_ticks_per_second());
    set_physics_process(true);
  }

  void _physics_process(double delta) override {
    (void)delta;
    if (godot::Engine::get_singleton()->get_physics_frames() -
            start_physics_frame_ >=
        static_cast<uint64_t>(duration_frames_)) {
      do_release();
      queue_free();
    } else if (keep_pressed_) {
      do_press();
    }
  }

private:
  void do_press() {
    auto *input = godot::Input::get_singleton();
    if (input) {
      dispatch_input_event(input, type_, key_, button_index_, position_,
                           has_position_, true, action_, mode_api_, true);
    }
  }

  void do_release() {
    auto *input = godot::Input::get_singleton();
    if (input) {
      dispatch_input_event(input, type_, key_, button_index_, position_,
                           has_position_, false, action_, mode_api_, true);
    }
  }
};

void schedule_release(const std::string &type, const godot::Key &key,
                      int64_t button_index, const godot::Vector2 &position,
                      bool has_position, const godot::StringName &action,
                      bool mode_api, int64_t duration_ms, bool keep_pressed) {
  GameBridgeDelayedRelease *release = memnew(GameBridgeDelayedRelease);
  int type_code = (type == "key") ? 0 : (type == "mouse_button") ? 1 : 2;
  release->setup(type_code, key, button_index, position, has_position, action,
                 mode_api, duration_ms / 1000.0, keep_pressed);
}

class GameBridgeClickPair : public godot::Node {
  GDCLASS(GameBridgeClickPair, godot::Node)

  int64_t button_index_ = 0;
  godot::Vector2 position_;
  bool has_position_ = false;
  int rounds_ = 1;
  int64_t start_frame_ = 0;
  bool released_once_ = false;
  bool pressed_twice_ = false;

protected:
  static void _bind_methods() {}

public:
  void setup(int64_t button_index, const godot::Vector2 &position,
             bool has_position, int rounds) {
    button_index_ = button_index;
    position_ = position;
    has_position_ = has_position;
    rounds_ = rounds;
    godot::SceneTree *tree = get_scene_tree();
    if (!tree) {
      memdelete(this);
      return;
    }
    tree->get_root()->add_child(this);
    auto *engine = godot::Engine::get_singleton();
    start_frame_ =
        engine ? static_cast<int64_t>(engine->get_physics_frames()) : 0;
    set_physics_process(true);
  }

  void _physics_process(double delta) override {
    (void)delta;
    auto *engine = godot::Engine::get_singleton();
    auto *input = godot::Input::get_singleton();
    if (!engine || !input) {
      queue_free();
      return;
    }
    int64_t elapsed = static_cast<int64_t>(engine->get_physics_frames()) -
                      start_frame_;
    if (!released_once_ && elapsed >= 2) {
      released_once_ = true;
      dispatch_input_event(input, 1, godot::KEY_NONE, button_index_, position_,
                           has_position_, false, godot::StringName(), false,
                           true);
      if (rounds_ < 2) {
        queue_free();
        return;
      }
    }
    if (rounds_ >= 2 && released_once_ && !pressed_twice_ && elapsed >= 4) {
      pressed_twice_ = true;
      dispatch_input_event(input, 1, godot::KEY_NONE, button_index_, position_,
                           has_position_, true, godot::StringName(), false,
                           true);
    }
    if (pressed_twice_ && elapsed >= 6) {
      dispatch_input_event(input, 1, godot::KEY_NONE, button_index_, position_,
                           has_position_, false, godot::StringName(), false,
                           true);
      queue_free();
    }
  }
};

void schedule_click(int64_t button_index, const godot::Vector2 &position,
                    bool has_position, int rounds) {
  GameBridgeClickPair *pair = memnew(GameBridgeClickPair);
  pair->setup(button_index, position, has_position, rounds);
}

class GameBridgeInputSequence : public godot::Node {
  GDCLASS(GameBridgeInputSequence, godot::Node)

  std::vector<JV> steps_;
  size_t index_ = 0;
  godot::Ref<godot::SceneTreeTimer> timer_;

protected:
  static void _bind_methods() {
    godot::ClassDB::bind_method(godot::D_METHOD("_on_step_timeout"),
                                &GameBridgeInputSequence::_on_step_timeout);
  }

public:
  void setup(std::vector<JV> steps) {
    steps_ = std::move(steps);
    godot::SceneTree *tree = get_scene_tree();
    if (!tree) {
      memdelete(this);
      return;
    }
    tree->get_root()->add_child(this);
    run_step();
  }

  void _on_step_timeout() {
    timer_.unref();
    run_step();
  }

private:
  void run_step() {
    if (index_ >= steps_.size()) {
      queue_free();
      return;
    }
    const JV &step = steps_[index_];
    int64_t delay_ms = 0;
    if (auto *d = step.Find("duration_ms")) {
      if (d->IsInt() && d->GetInt() > 0)
        delay_ms = d->GetInt();
    }
    std::string step_err = inject_step(step);
    if (!step_err.empty()) {

      push_game_error("game_bridge.cpp", "op_input sequence", 0,
                      "sequence step " + std::to_string(index_ + 1) +
                          " failed: " + step_err,
                      "", false, {});
    }
    index_++;
    if (index_ >= steps_.size()) {
      queue_free();
      return;
    }
    godot::SceneTree *tree = get_scene_tree();
    if (!tree) {
      queue_free();
      return;
    }

    timer_ = tree->create_timer(static_cast<double>(delay_ms) / 1000.0, true,
                                false, true);
    if (timer_.is_valid()) {
      godot::Error err = timer_->connect(
          "timeout",
          godot::Callable(this, godot::StringName("_on_step_timeout")));
      if (err != godot::OK)
        queue_free();
    } else {
      queue_free();
    }
  }
};

char ascii_upper(char c) {
  return static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
}

godot::Key parse_keycode(const JV &keycode) {
  auto parse_int_key = [](int64_t value) -> godot::Key {
    if (value > 0 && value <= 0xFFFFFF)
      return static_cast<godot::Key>(value);
    return godot::KEY_NONE;
  };
  if (keycode.IsInt())
    return parse_int_key(keycode.GetInt());
  if (!keycode.IsString())
    return godot::KEY_NONE;

  std::string s = keycode.GetString();
  return parse_int_key(input_map_ops::resolve_key_name_code(s));
}

std::string invalid_keycode_error(const JV &keycode) {
  const std::string raw =
      keycode.IsString() ? keycode.GetString() : std::to_string(keycode.GetInt());
  return "invalid keycode: " + raw +
         " — use a bare letter/digit (e.g. P, 0), a KEY_* name (e.g. KEY_P, "
         "KEY_SPACE) or a numeric key code (e.g. 4194309)";
}

bool extract_vec2(const JV &value, godot::Vector2 &out) {
  if (!value.IsObject())
    return false;
  auto *x = value.Find("x");
  auto *y = value.Find("y");
  if (!x || !y || !x->IsNumber() || !y->IsNumber())
    return false;
  double px = x->IsInt() ? static_cast<double>(x->GetInt()) : x->GetDouble();
  double py = y->IsInt() ? static_cast<double>(y->GetInt()) : y->GetDouble();
  out = godot::Vector2(px, py);
  return true;
}

bool extract_position(const JV &params, godot::Vector2 &out) {
  auto *pos_p = params.Find("position");
  if (!pos_p)
    return false;
  return extract_vec2(*pos_p, out);
}

bool param_pressed(const JV &params, bool default_value) {
  if (auto *p = params.Find("pressed")) {
    if (p->IsBool())
      return p->GetBool();
  }
  return default_value;
}

godot::Transform2D root_screen_transform() {
  godot::SceneTree *tree = get_scene_tree();
  if (!tree)
    return godot::Transform2D();
  godot::Window *root = tree->get_root();
  if (!root)
    return godot::Transform2D();
  return root->get_screen_transform();
}

godot::Vector2 to_window_position(const godot::Vector2 &viewport_point) {
  return coords::viewport_point_to_window(root_screen_transform(),
                                          viewport_point);
}

std::string step_type(const JV &step) {
  if (auto *k = step.Find("kind")) {
    if (k->IsString())
      return k->GetString();
  }
  if (auto *t = step.Find("type")) {
    if (t->IsString())
      return t->GetString();
  }
  return "";
}

std::string inject_step(const JV &step) {
  std::string type = step_type(step);
  if (type.empty()) {
    return "input requires kind "
           "(key|mouse_button|mouse_motion|wheel|action)";
  }

  auto *input = godot::Input::get_singleton();
  if (!input)
    return "Input singleton not available";

  std::string mode = "event";
  if (auto *mode_p = step.Find("mode")) {
    if (mode_p->IsString())
      mode = mode_p->GetString();
  }

  bool mode_api = (mode == "api");
  bool keep_pressed = (mode == "hold");
  std::string coord_space = "window";
  if (auto *space_p = step.Find("coord_space")) {
    if (!space_p->IsString() || (space_p->GetString() != "window" &&
                                 space_p->GetString() != "viewport"))
      return "input coord_space must be window|viewport";
    coord_space = space_p->GetString();
  }
  const bool viewport_space = (coord_space == "viewport");
  int64_t duration_ms = 0;
  if (auto *dur_p = step.Find("duration_ms")) {
    if (dur_p->IsInt() && dur_p->GetInt() > 0)
      duration_ms = dur_p->GetInt();
  }
  bool pressed = param_pressed(step, true);

  std::string release_type;
  godot::Key key = godot::KEY_NONE;
  int64_t button_index = 0;
  godot::Vector2 pos;
  bool has_pos = false;
  godot::StringName action;

  if (type == "key") {
    auto *kc = step.Find("keycode");
    if (!kc || !(kc->IsInt() || kc->IsString())) {
      return "input key requires keycode (numeric key code or key name)";
    }
    key = parse_keycode(*kc);
    if (key == godot::KEY_NONE)
      return invalid_keycode_error(*kc);
    if (pressed) {
      dispatch_input_event(input, 0, key, 0, pos, has_pos, false,
                           godot::StringName(), false, true);
    }
    dispatch_input_event(input, 0, key, 0, pos, has_pos, pressed,
                         godot::StringName(), false, true);
    release_type = "key";
  } else if (type == "mouse_button") {
    auto *bi = step.Find("button_index");
    if (!bi || !bi->IsInt()) {
      return "input mouse_button requires button_index (integer)";
    }
    button_index = bi->GetInt();
    if (!game_bridge_input_detail::mouse_button_index_is_valid(button_index))
      return "input mouse_button button_index must be 1-3 (1=left, 2=right, "
             "3=middle)";
    if (extract_position(step, pos)) {
      has_pos = true;
      if (viewport_space)
        pos = to_window_position(pos);
    }
    bool click = false;
    if (auto *click_p = step.Find("click")) {
      if (click_p->IsBool())
        click = click_p->GetBool();
    }
    bool double_click = false;
    if (auto *double_p = step.Find("double_click")) {
      if (double_p->IsBool())
        double_click = double_p->GetBool();
    }
    if (click || double_click) {
      dispatch_input_event(input, 1, key, button_index, pos, has_pos, false,
                           godot::StringName(), false, true);
      dispatch_input_event(input, 1, key, button_index, pos, has_pos, true,
                           godot::StringName(), false, true);
      schedule_click(button_index, pos, has_pos, double_click ? 2 : 1);
      return "";
    }
    if (pressed) {
      dispatch_input_event(input, 1, key, button_index, pos, has_pos, false,
                           godot::StringName(), false, true);
    }
    dispatch_input_event(input, 1, key, button_index, pos, has_pos, pressed,
                         godot::StringName(), false, true);
    release_type = "mouse_button";
  } else if (type == "mouse_motion") {
    if (!extract_position(step, pos))
      return "input mouse_motion requires position {x, y}";
    has_pos = true;
    if (viewport_space)
      pos = to_window_position(pos);
    godot::Vector2 relative;
    if (auto *relative_p = step.Find("relative")) {
      if (!extract_vec2(*relative_p, relative))
        return "input mouse_motion relative must contain numeric x and y";
    }
    godot::Ref<godot::InputEventMouseMotion> ev;
    ev.instantiate();
    ev->set_position(pos);
    ev->set_global_position(pos);
    ev->set_relative(relative);
    input->parse_input_event(ev);
    input->flush_buffered_events();
    return "";
  } else if (type == "wheel") {
    int64_t wheel_button = 0;
    if (auto *bi = step.Find("button_index")) {
      if (!bi->IsInt())
        return "input wheel button_index must be an integer (4-7)";
      wheel_button = bi->GetInt();
      if (wheel_button < godot::MOUSE_BUTTON_WHEEL_UP ||
          wheel_button > godot::MOUSE_BUTTON_WHEEL_RIGHT)
        return "input wheel button_index must be 4-7 "
               "(up|down|left|right)";
    } else {
      auto *dir = step.Find("direction");
      if (!dir || !dir->IsString())
        return "input wheel requires direction (up|down|left|right) or "
               "button_index (4-7)";
      std::string direction = dir->GetString();
      for (auto &c : direction)
        c = ascii_upper(c);
      if (direction == "UP")
        wheel_button = godot::MOUSE_BUTTON_WHEEL_UP;
      else if (direction == "DOWN")
        wheel_button = godot::MOUSE_BUTTON_WHEEL_DOWN;
      else if (direction == "LEFT")
        wheel_button = godot::MOUSE_BUTTON_WHEEL_LEFT;
      else if (direction == "RIGHT")
        wheel_button = godot::MOUSE_BUTTON_WHEEL_RIGHT;
      else
        return "invalid wheel direction: " + dir->GetString() +
               " (expected up|down|left|right)";
    }
    int64_t amount = 1;
    if (auto *amount_p = step.Find("amount")) {
      if (!amount_p->IsInt() || amount_p->GetInt() < 1 ||
          amount_p->GetInt() > 10)
        return "input wheel amount must be an integer between 1 and 10";
      amount = amount_p->GetInt();
    }
    if (extract_position(step, pos)) {
      has_pos = true;
      if (viewport_space)
        pos = to_window_position(pos);
    }
    const float factor = static_cast<float>(amount);
    dispatch_input_event(input, 1, key, wheel_button, pos, has_pos, true,
                         godot::StringName(), false, true, factor);
    dispatch_input_event(input, 1, key, wheel_button, pos, has_pos, false,
                         godot::StringName(), false, true, factor);
    return "";
  } else if (type == "action") {
    auto *act = step.Find("action");
    if (!act || !act->IsString()) {
      return "input action requires action (string)";
    }
    action = godot::StringName(act->GetString().c_str());
    if (pressed) {

      input->action_release(action);
    }
    dispatch_input_event(input, 2, key, button_index, pos, has_pos, pressed,
                         action, mode_api, true);
    release_type = "action";
  } else {
    return "unknown input type: " + type;
  }

  if (pressed && duration_ms > 0 && !release_type.empty()) {
    schedule_release(release_type, key, button_index, pos, has_pos, action,
                     mode_api, duration_ms, keep_pressed);
  }
  return "";
}

JV inject_duration_sequence(const JV &seq_value) {
  if (!seq_value.IsArray()) {
    return error_result("input sequence must be an array");
  }
  const auto &items = seq_value.GetArray();
  if (items.empty()) {
    return error_result("input sequence must not be empty");
  }
  std::vector<JV> steps;
  steps.reserve(items.size());
  for (const JV &item : items) {
    if (!item.IsObject()) {
      return error_result("input sequence item must be an object with "
                          "type/keycode or type/action fields");
    }
    steps.push_back(item);
  }
  GameBridgeInputSequence *seq = memnew(GameBridgeInputSequence);
  seq->setup(std::move(steps));
  JV inner(JV::object_tag);
  inner["sequence"] = JV("scheduled");
  inner["steps"] = JV(static_cast<int64_t>(items.size()));
  return bridge_ok_result(std::move(inner));
}

constexpr size_t GDA_SEQUENCE_MAX_ITEMS = 256;
constexpr int64_t GDA_SEQUENCE_FRAME_BUDGET_MS = 33;
constexpr int64_t GDA_SEQUENCE_BASE_TIMEOUT_MS = 2000;
constexpr int64_t GDA_SEQUENCE_MAX_STEP_MS = 1000;
constexpr int64_t GDA_SEQUENCE_MAX_AT_FRAME =
    GDA_MAX_TIMEOUT_MS / GDA_SEQUENCE_FRAME_BUDGET_MS < 256 * 1000
        ? GDA_MAX_TIMEOUT_MS / GDA_SEQUENCE_FRAME_BUDGET_MS
        : 256 * 1000;

bool saturating_mul_add(int64_t value, int64_t multiplier, int64_t addend,
                        int64_t *out) {
  if (value < 0 || multiplier <= 0 || addend < 0 ||
      value > (std::numeric_limits<int64_t>::max() - addend) / multiplier)
    return false;
  *out = value * multiplier + addend;
  return true;
}

struct FrameInputItem {
  int64_t at_frame = 0;
  JV payload;
};

class GameBridgeFrameSequence : public godot::Node {
  GDCLASS(GameBridgeFrameSequence, godot::Node)

  int64_t request_id_ = 0;
  std::vector<FrameInputItem> pending_;
  int64_t executed_ = 0;
  std::size_t total_ = 0;
  bool failed_ = false;
  uint64_t start_physics_frame_ = 0;
  uint64_t start_ticks_ = 0;
  int64_t timeout_ms_ = 0;
  bool finished_ = false;

protected:
  static void _bind_methods() {}

public:
  void setup(int64_t request_id, std::vector<FrameInputItem> items,
             int64_t timeout_ms) {
    request_id_ = request_id;
    total_ = items.size();
    pending_ = std::move(items);
    timeout_ms_ = timeout_ms;
    godot::SceneTree *tree = get_scene_tree();
    if (!tree) {
      memdelete(this);
      return;
    }
    set_process_mode(godot::Node::PROCESS_MODE_ALWAYS);
    set_physics_process(true);
    tree->get_root()->add_child(this);
    auto *engine = godot::Engine::get_singleton();
    start_physics_frame_ = engine ? engine->get_physics_frames() : 0;
    start_ticks_ = godot::Time::get_singleton()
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

  void _physics_process(double delta) override {
    (void)delta;
    if (finished_)
      return;
    auto *engine = godot::Engine::get_singleton();
    if (!engine)
      return;
    int64_t relative_frame = static_cast<int64_t>(
        engine->get_physics_frames() - start_physics_frame_);
    std::vector<FrameInputItem> remaining;
    remaining.reserve(pending_.size());
    for (FrameInputItem &item : pending_) {
      if (item.at_frame <= relative_frame) {
        std::string err = inject_step(item.payload);
        if (!err.empty()) {
          failed_ = true;
          push_game_error("game_bridge_input.cpp", "op_input_sequence", 0,
                          "input_sequence item at_frame " +
                              std::to_string(item.at_frame) +
                              " failed: " + err,
                          "", false, {});
        } else {
          executed_++;
        }
      } else {
        remaining.push_back(std::move(item));
      }
    }
    pending_.swap(remaining);
    if (pending_.empty()) {
      finish(game_bridge_input_detail::sequence_should_complete(
          failed_, static_cast<std::size_t>(executed_), total_));
      return;
    }
    auto *time = godot::Time::get_singleton();
    if (time &&
        time->get_ticks_msec() - start_ticks_ >=
            static_cast<uint64_t>(timeout_ms_))
      finish(false);
  }

private:
  void finish(bool completed) {
    finished_ = true;
    unregister_cancel_handler(request_id_);
    JV body(JV::object_tag);
    body["completed"] = JV(completed);
    body["executed"] = JV(executed_);
    send_response(request_id_, bridge_ok_result(std::move(body)));
    queue_free();
  }
};

} // namespace

JV op_input(const JV &params, int64_t request_id) {
  (void)request_id;
  if (auto *seq_p = params.Find("sequence")) {

    return inject_duration_sequence(*seq_p);
  }
  auto *type_p = params.Find("type");
  std::string unknown = unknown_field(
      params, {"type", "keycode", "pressed", "button_index", "position",
               "action", "duration_ms", "mode", "sequence", "direction",
               "amount", "relative", "click", "double_click", "coord_space"});
  if (!unknown.empty())
    return error_result("unknown input parameter: " + unknown);
  if (!type_p || !type_p->IsString()) {
    return error_result(
        "input requires type (key|mouse_button|wheel|mouse_motion|action)");
  }
  if (type_p->GetString() != "key" && type_p->GetString() != "mouse_button" &&
      type_p->GetString() != "wheel" &&
      type_p->GetString() != "mouse_motion" &&
      type_p->GetString() != "action")
    return error_result(
        "input type must be key|mouse_button|wheel|mouse_motion|action");
  if (auto *direction = params.Find("direction");
      direction && !direction->IsString())
    return error_result("input direction must be a string");
  if (auto *amount = params.Find("amount");
      amount && (!amount->IsInt() || amount->GetInt() < 1 ||
                 amount->GetInt() > 10))
    return error_result("input amount must be an integer between 1 and 10");
  if (auto *pressed = params.Find("pressed"); pressed && !pressed->IsBool())
    return error_result("input pressed must be a boolean");
  if (auto *click = params.Find("click"); click && !click->IsBool())
    return error_result("input click must be a boolean");
  if (auto *double_click = params.Find("double_click");
      double_click && !double_click->IsBool())
    return error_result("input double_click must be a boolean");
  if (auto *duration = params.Find("duration_ms"); duration &&
      (!duration->IsInt() || duration->GetInt() < 0))
    return error_result("input duration_ms must be a non-negative integer");
  if (auto *mode = params.Find("mode"); mode &&
      (!mode->IsString() || (mode->GetString() != "event" &&
                             mode->GetString() != "api" && mode->GetString() != "hold")))
    return error_result("input mode must be event|api|hold");
  if (auto *space = params.Find("coord_space"); space &&
      (!space->IsString() || (space->GetString() != "window" &&
                              space->GetString() != "viewport")))
    return error_result("input coord_space must be window|viewport");
  if (auto *position = params.Find("position"); position) {
    std::string position_unknown = unknown_field(*position, {"x", "y"});
    if (!position_unknown.empty())
      return error_result("unknown input position parameter: " + position_unknown);
    if (!position->IsObject() || !position->Find("x") || !position->Find("y") ||
        !position->Find("x")->IsNumber() || !position->Find("y")->IsNumber())
      return error_result("input position must contain numeric x and y");
  }
  if (auto *relative = params.Find("relative")) {
    std::string relative_unknown = unknown_field(*relative, {"x", "y"});
    if (!relative_unknown.empty())
      return error_result("unknown input relative parameter: " +
                          relative_unknown);
    godot::Vector2 relative_value;
    if (!extract_vec2(*relative, relative_value))
      return error_result("input relative must contain numeric x and y");
  }
  std::string step_err = inject_step(params);
  if (!step_err.empty())
    return error_result(step_err);

  bool pressed = param_pressed(params, true);
  JV r(JV::object_tag);
  r["result"] = JV("ok");
  if (pressed) {
    auto *engine = godot::Engine::get_singleton();
    if (engine) {
      r["injected_at_physics_frame"] =
          JV(static_cast<int64_t>(engine->get_physics_frames()));
      r["expected_visible_frame"] =
          JV(static_cast<int64_t>(engine->get_physics_frames() + 1));

      r[GDA_FIELD_PARSED_PHYSICS_FRAME] =
          JV(static_cast<int64_t>(engine->get_physics_frames()));
      r[GDA_FIELD_PARSED_PROCESS_FRAME] =
          JV(static_cast<int64_t>(engine->get_process_frames()));
    }
    if (auto *tree = get_scene_tree()) {
      if (tree->is_paused()) {
        r["warning"] = JV("game paused: transient input edge will not be "
                          "consumed by physics callbacks while paused");
      }
    }
  }
  return r;
}

JV op_input_wait(const JV &params, int64_t request_id) {
  std::string unknown = unknown_field(params, {"action", "state", "inject",
                                                "timeout_ms"});
  if (!unknown.empty())
    return error_result("unknown input_wait parameter: " + unknown);
  auto *act = params.Find("action");
  if (!act || !act->IsString()) {
    return error_result("input_wait requires action (string)");
  }
  std::string state = "just_pressed";
  if (auto *state_p = params.Find("state")) {
    if (!state_p->IsString())
      return error_result("input_wait state must be a string");
    state = state_p->GetString();
  }
  int state_kind;
  if (state == "just_pressed")
    state_kind = 0;
  else if (state == "just_released")
    state_kind = 1;
  else if (state == "pressed")
    state_kind = 2;
  else
    return error_result(
        "input_wait state must be just_pressed|just_released|pressed");

  int64_t timeout_ms = 2000;
  if (auto *tp = params.Find("timeout_ms")) {
    if (tp->IsInt() && tp->GetInt() > 0)
      timeout_ms = tp->GetInt();
  }
  if (timeout_ms > GDA_MAX_TIMEOUT_MS)
    timeout_ms = GDA_MAX_TIMEOUT_MS;

  godot::SceneTree *tree = get_scene_tree();
  if (!tree)
    return error_result("no scene tree");
  godot::Node *root = tree->get_root();
  if (!root)
    return error_result("no root node");

  if (auto *inject_p = params.Find("inject")) {
    if (!inject_p->IsObject())
      return error_result("input_wait inject must be an object");
    JV inj_result = op_input(*inject_p, request_id);
    if (inj_result.Contains("error"))
      return inj_result;
  }

  GameBridgeInputWatcher *watcher = memnew(GameBridgeInputWatcher);
  watcher->setup(request_id, godot::StringName(act->GetString().c_str()),
                 state_kind, timeout_ms / 1000.0);
  root->add_child(watcher);
  register_cancel_handler(request_id, [watcher] { watcher->cancel(); });
  return JV();
}

JV op_input_sequence(const JV &params, int64_t request_id) {
  std::string unknown =
      unknown_field(params, {"inputs", "timeout_ms", "coord_space"});
  if (!unknown.empty())
    return error_result("unknown input_sequence parameter: " + unknown);
  auto *inputs_p = params.Find("inputs");
  if (!inputs_p || !inputs_p->IsArray())
    return error_result("input_sequence requires inputs (array)");
  const auto &items = inputs_p->GetArray();
  if (items.empty())
    return error_result("input_sequence inputs must not be empty");
  if (items.size() > GDA_SEQUENCE_MAX_ITEMS)
    return error_result("input_sequence inputs exceeds maximum of " +
                        std::to_string(GDA_SEQUENCE_MAX_ITEMS) + " items");
  std::string sequence_space = "window";
  if (auto *space_p = params.Find("coord_space")) {
    if (!space_p->IsString() || (space_p->GetString() != "window" &&
                                 space_p->GetString() != "viewport"))
      return error_result("input_sequence coord_space must be window|viewport");
    sequence_space = space_p->GetString();
  }

  std::vector<FrameInputItem> timed;
  timed.reserve(items.size());
  int64_t max_at_frame = 0;
  int64_t max_step_ms = 0;
  for (const JV &item : items) {
    if (!item.IsObject())
      return error_result(
          "each input_sequence item must be an object with kind and at_frame");
    auto *frame_p = item.Find("at_frame");
    if (!frame_p || !frame_p->IsInt() || frame_p->GetInt() < 0 ||
        frame_p->GetInt() > GDA_SEQUENCE_MAX_AT_FRAME)
      return error_result(
          "each input_sequence item requires at_frame between 0 and " +
          std::to_string(GDA_SEQUENCE_MAX_AT_FRAME) +
          " (physics frame offset)");
    std::string item_unknown = unknown_field(
        item, {"kind", "type", "at_frame", "keycode", "pressed",
               "button_index", "position", "action", "duration_ms", "mode",
               "direction", "amount", "relative", "click", "double_click",
               "coord_space"});
    if (!item_unknown.empty())
      return error_result("unknown input_sequence item parameter: " +
                          item_unknown);
    auto *kind_p = item.Find("kind");
    if (kind_p && !kind_p->IsString())
      return error_result("input_sequence item kind must be a string");
    if (auto *mode = item.Find("mode"); mode && !mode->IsString())
      return error_result("input_sequence item mode must be a string");
    if (auto *space = item.Find("coord_space"); space &&
        (!space->IsString() || (space->GetString() != "window" &&
                                space->GetString() != "viewport")))
      return error_result(
          "input_sequence item coord_space must be window|viewport");
    if (auto *pressed = item.Find("pressed"); pressed && !pressed->IsBool())
      return error_result("input_sequence item pressed must be a boolean");
    if (auto *click = item.Find("click"); click && !click->IsBool())
      return error_result("input_sequence item click must be a boolean");
    if (auto *double_click = item.Find("double_click");
        double_click && !double_click->IsBool())
      return error_result("input_sequence item double_click must be a boolean");
    if (auto *duration_p = item.Find("duration_ms")) {
      if (!duration_p->IsInt() || duration_p->GetInt() <= 0)
        return error_result(
            "input_sequence item duration_ms must be a positive integer");
      if (duration_p->GetInt() > max_step_ms)
        max_step_ms = duration_p->GetInt();
    }
    FrameInputItem entry;
    entry.at_frame = frame_p->GetInt();
    entry.payload = item;
    if (!entry.payload.Find("coord_space"))
      entry.payload["coord_space"] = JV(sequence_space);
    if (entry.at_frame > max_at_frame)
      max_at_frame = entry.at_frame;
    timed.push_back(std::move(entry));
  }

  godot::SceneTree *tree = get_scene_tree();
  if (!tree)
    return error_result("no scene tree");
  godot::Node *root = tree->get_root();
  if (!root)
    return error_result("no root node");

  int64_t timeout_ms = 0;
  if (!saturating_mul_add(max_at_frame, GDA_SEQUENCE_FRAME_BUDGET_MS,
                          GDA_SEQUENCE_BASE_TIMEOUT_MS, &timeout_ms))
    return error_result("input_sequence at_frame exceeds maximum of " +
                        std::to_string(GDA_SEQUENCE_MAX_AT_FRAME));
  if (auto *tp = params.Find("timeout_ms")) {
    if (tp->IsInt() && tp->GetInt() > 0)
      timeout_ms = tp->GetInt();
  }
  if (timeout_ms > GDA_MAX_TIMEOUT_MS)
    timeout_ms = GDA_MAX_TIMEOUT_MS;
  const runtime_budget::SequencePlanVerdict plan =
      runtime_budget::validate_sequence_plan(
          items.size(), max_step_ms, timeout_ms, GDA_SEQUENCE_MAX_ITEMS,
          GDA_SEQUENCE_MAX_STEP_MS, GDA_MAX_TIMEOUT_MS);
  if (plan.failure != runtime_budget::SequencePlanFailure::kNone) {
    const char *code =
        plan.failure == runtime_budget::SequencePlanFailure::kTooManyItems
            ? "too_many_items"
            : plan.failure == runtime_budget::SequencePlanFailure::kStepTooLong
                  ? "step_too_long"
                  : "total_too_long";
    JV body = error_result("input_sequence budget rejected");
    body["code"] = JV(code);
    body["max_items"] = JV(static_cast<int64_t>(GDA_SEQUENCE_MAX_ITEMS));
    body["max_step_ms"] = JV(GDA_SEQUENCE_MAX_STEP_MS);
    body["max_timeout_ms"] = JV(GDA_MAX_TIMEOUT_MS);
    return body;
  }
  timeout_ms = plan.timeout_ms;

  GameBridgeFrameSequence *seq = memnew(GameBridgeFrameSequence);
  seq->setup(request_id, std::move(timed), timeout_ms);
  register_cancel_handler(request_id, [seq] { seq->cancel(); });
  return JV();
}

JV op_input_status(const JV &params) {
  auto *act = params.Find("action");
  if (!act || !act->IsString()) {
    return error_result("input_status requires action (string)");
  }
  auto *input = godot::Input::get_singleton();
  if (!input)
    return error_result("Input singleton not available");
  auto *engine = godot::Engine::get_singleton();
  if (!engine)
    return error_result("Engine singleton not available");
  godot::StringName action(act->GetString().c_str());
  JV r(JV::object_tag);
  r["pressed"] = JV(input->is_action_pressed(action));
  r["just_pressed"] = JV(input->is_action_just_pressed(action));
  r["just_released"] = JV(input->is_action_just_released(action));
  r["physics_frame"] = JV(static_cast<int64_t>(engine->get_physics_frames()));
  r["paused"] = JV(get_scene_tree() ? get_scene_tree()->is_paused() : false);
  return bridge_ok_result(std::move(r));
}

void register_input_bridge_classes() {
  godot::ClassDB::register_class<GameBridgeInputWatcher>();
  godot::ClassDB::register_class<GameBridgeDelayedRelease>();
  godot::ClassDB::register_class<GameBridgeClickPair>();
  godot::ClassDB::register_class<GameBridgeInputSequence>();
  godot::ClassDB::register_class<GameBridgeFrameSequence>();
}

} // namespace game_bridge
} // namespace runtime
} // namespace godot_autopilot
