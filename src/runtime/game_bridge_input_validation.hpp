#ifndef GODOT_AUTOPILOT_GAME_BRIDGE_INPUT_VALIDATION_HPP
#define GODOT_AUTOPILOT_GAME_BRIDGE_INPUT_VALIDATION_HPP

#include <cstddef>
#include <cstdint>

namespace godot_autopilot {
namespace game_bridge_input_detail {

constexpr int64_t kMinMouseButton = 1;
constexpr int64_t kMaxMouseButton = 3;

inline bool mouse_button_index_is_valid(int64_t button_index) {
  return button_index >= kMinMouseButton && button_index <= kMaxMouseButton;
}

inline bool sequence_should_complete(bool any_failed, std::size_t executed,
                                     std::size_t total) {
  return !any_failed && executed == total;
}

} // namespace game_bridge_input_detail
} // namespace godot_autopilot

#endif
