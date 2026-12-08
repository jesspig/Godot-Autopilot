#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kGameParts0Tools[] = {
    "editor_scene_control",
};
inline constexpr FlagSpec kGameParts0Flags[] = {
    FlagSpec{"--headless", FlagType::kBoolean, FlagScope::kCommand, "Run headless", nullptr, 0},
    FlagSpec{"--play", FlagType::kBoolean, FlagScope::kCommand, "Play the current scene", nullptr, 0},
};

inline constexpr std::string_view kGameParts1Tools[] = {
    "editor_scene_control",
};
inline constexpr FlagSpec kGameParts1Flags[] = {
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm the game runtime change", nullptr, 0},
};

inline constexpr std::string_view kGameParts2Tools[] = {
    "get_game_state",
};

inline constexpr std::string_view kGameParts3Tools[] = {
    "editor_scene_control",
};
inline constexpr FlagSpec kGameParts3Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Scene path to open first", nullptr, 0},
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm the game runtime change", nullptr, 0},
};

inline constexpr std::string_view kGameParts4Tools[] = {
    "game_input",
};
inline constexpr FlagSpec kGameParts4Flags[] = {
    FlagSpec{"--type", FlagType::kString, FlagScope::kCommand, "Input type: key, mouse_button, wheel, mouse_motion, action", nullptr, 0},
    FlagSpec{"--mode", FlagType::kString, FlagScope::kCommand, "Input mode: event, api, or hold", nullptr, 0},
    FlagSpec{"--event", FlagType::kString, FlagScope::kCommand, "Input event as JSON", nullptr, 0},
    FlagSpec{"--duration", FlagType::kNumber, FlagScope::kCommand, "Hold duration in milliseconds", nullptr, 0},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Input arguments from a JSON file (use - for stdin)", nullptr, 0},
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm the game runtime change", nullptr, 0},
};

inline constexpr std::string_view kGameParts5Tools[] = {
    "capture_editor_viewport",
};
inline constexpr FlagSpec kGameParts5Flags[] = {
    FlagSpec{"--target", FlagType::kString, FlagScope::kCommand, "Capture target: editor or game", nullptr, 0},
    FlagSpec{"--save", FlagType::kBoolean, FlagScope::kCommand, "Write the PNG to the capture folder", nullptr, 0},
    FlagSpec{"--dir", FlagType::kString, FlagScope::kCommand, "Save directory", nullptr, 0},
    FlagSpec{"--after-frames", FlagType::kNumber, FlagScope::kCommand, "Wait for N rendered frames", nullptr, 0},
    FlagSpec{"--when", FlagType::kString, FlagScope::kCommand, "GDScript condition expression", nullptr, 0},
    FlagSpec{"--scale", FlagType::kNumber, FlagScope::kCommand, "Nearest-neighbour upscale factor", nullptr, 0},
    FlagSpec{"--timeout", FlagType::kString, FlagScope::kCommand, "Capture timeout in seconds", nullptr, 0},
};

inline constexpr std::string_view kGameParts6Tools[] = {
    "game_script",
};
inline constexpr std::string_view kGameParts6Flag0Conflicts[] = {
    "--args-file",
};
inline constexpr std::string_view kGameParts6Flag1Conflicts[] = {
    "--source",
};
inline constexpr FlagSpec kGameParts6Flags[] = {
    FlagSpec{"--source", FlagType::kString, FlagScope::kCommand, "GDScript source", kGameParts6Flag0Conflicts, 1},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Execution arguments from a JSON file (use - for stdin)", kGameParts6Flag1Conflicts, 1},
    FlagSpec{"--timeout", FlagType::kString, FlagScope::kCommand, "Execution timeout in seconds", nullptr, 0},
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm the game runtime change", nullptr, 0},
};

inline constexpr std::string_view kGameParts7Tools[] = {
    "game_input",
};
inline constexpr FlagSpec kGameParts7Flags[] = {
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Timeline arguments from a JSON file (use - for stdin)", nullptr, 0},
    FlagSpec{"--timeout", FlagType::kString, FlagScope::kCommand, "Execution timeout in seconds", nullptr, 0},
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm the game runtime change", nullptr, 0},
};

inline constexpr CommandSpec kGameCommands[] = {
    CommandSpec{"game", "start", "Run the game", kGameParts0Tools, 1, nullptr, 0, kGameParts0Flags, 2, RiskLevel::kNone, false},
    CommandSpec{"game", "stop", "Stop the game", kGameParts1Tools, 1, nullptr, 0, kGameParts1Flags, 1, RiskLevel::kHigh, false},
    CommandSpec{"game", "status", "Show game run status", kGameParts2Tools, 1, nullptr, 0, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"game", "play", "Play the edited scene", kGameParts3Tools, 1, nullptr, 0, kGameParts3Flags, 2, RiskLevel::kHigh, false},
    CommandSpec{"game", "input", "Queue one input event in the running game", kGameParts4Tools, 1, nullptr, 0, kGameParts4Flags, 6, RiskLevel::kHigh, false},
    CommandSpec{"game", "capture", "Capture an editor or game viewport image", kGameParts5Tools, 1, nullptr, 0, kGameParts5Flags, 7, RiskLevel::kLow, false},
    CommandSpec{"game", "eval", "Run GDScript inside the running game", kGameParts6Tools, 1, nullptr, 0, kGameParts6Flags, 4, RiskLevel::kHigh, false},
    CommandSpec{"game", "scenario", "Fire an input timeline in the running game", kGameParts7Tools, 1, nullptr, 0, kGameParts7Flags, 3, RiskLevel::kHigh, false},
};

inline constexpr std::size_t kGameCommandCount = 8;

}  // namespace spec
}  // namespace cli
}  // namespace gda
