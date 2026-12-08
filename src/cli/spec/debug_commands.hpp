#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kDebugParts0Tools[] = {
    "system_status",
    "get_editor_state",
    "get_game_state",
    "trace.get",
};
inline constexpr FlagSpec kDebugParts0Flags[] = {
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kDebugParts1Tools[] = {
    "get_debugger_stream",
    "get_game_log_entries",
};
inline constexpr FlagSpec kDebugParts1Flags[] = {
    FlagSpec{"--limit", FlagType::kNumber, FlagScope::kCommand, "Maximum number of entries", nullptr, 0},
    FlagSpec{"--level", FlagType::kString, FlagScope::kCommand, "Minimum log level", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kDebugParts2Tools[] = {
    "get_debugger_stream",
};
inline constexpr FlagSpec kDebugParts2Flags[] = {
    FlagSpec{"--limit", FlagType::kNumber, FlagScope::kCommand, "Maximum number of entries", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kDebugParts3Tools[] = {
    "get_debug_stack",
    "get_debugger_scene_tree",
};
inline constexpr FlagSpec kDebugParts3Flags[] = {
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kDebugParts4Tools[] = {
    "get_debug_info",
    "get_debug_object_info",
};
inline constexpr FlagSpec kDebugParts4Flags[] = {
    FlagSpec{"--action", FlagType::kString, FlagScope::kCommand, "Debug info action: object, node, memory, catalog, or monitors", nullptr, 0},
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Object or node path", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kDebugParts5Tools[] = {
    "trace.get",
};
inline constexpr FlagSpec kDebugParts5Flags[] = {
    FlagSpec{"--traceparent", FlagType::kString, FlagScope::kCommand, "Explicit traceparent", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kDebugParts6Tools[] = {
    "editor_scene_control",
    "game_input",
    "get_game_evidence",
    "capture_editor_viewport",
    "get_debugger_stream",
};
inline constexpr FlagSpec kDebugParts6Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Scene path to play", nullptr, 0},
    FlagSpec{"--target", FlagType::kString, FlagScope::kCommand, "Capture target: editor or game", nullptr, 0},
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm the game runtime change", nullptr, 0},
    FlagSpec{"--detach", FlagType::kBoolean, FlagScope::kCommand, "Return the task id immediately and stream progress to stderr", nullptr, 0},
    FlagSpec{"--after-frames", FlagType::kNumber, FlagScope::kCommand, "Wait for N rendered frames before capture", nullptr, 0},
    FlagSpec{"--when", FlagType::kString, FlagScope::kCommand, "GDScript condition for capture", nullptr, 0},
    FlagSpec{"--timeout", FlagType::kNumber, FlagScope::kCommand, "Step timeout in seconds", nullptr, 0},
};

inline constexpr std::string_view kDebugParts7Tools[] = {
    "get_debugger_stream",
    "get_game_log_entries",
    "trace.get",
    "game_monitor",
};
inline constexpr FlagSpec kDebugParts7Flags[] = {
    FlagSpec{"--label", FlagType::kString, FlagScope::kCommand, "Incident label", nullptr, 0},
    FlagSpec{"--report-file", FlagType::kString, FlagScope::kCommand, "Write the report as JSON to this path", nullptr, 0},
    FlagSpec{"--image", FlagType::kString, FlagScope::kCommand, "Path of an existing PNG evidence image", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kDebugParts8Tools[] = {
    "get_debugger_stream",
};
inline constexpr PositionalSpec kDebugParts8Positional[] = {
    PositionalSpec{"id", false, true, "Instance id"},
};

inline constexpr std::string_view kDebugParts9Tools[] = {
    "execute_script",
};
inline constexpr PositionalSpec kDebugParts9Positional[] = {
    PositionalSpec{"expression", false, true, "Expression to evaluate"},
};
inline constexpr FlagSpec kDebugParts9Flags[] = {
    FlagSpec{"--timeout", FlagType::kString, FlagScope::kCommand, "Evaluation timeout in seconds", nullptr, 0},
};

inline constexpr CommandSpec kDebugCommands[] = {
    CommandSpec{"debug", "status", "Assemble editor, game, and trace status into one incident snapshot", kDebugParts0Tools, 4, nullptr, 0, kDebugParts0Flags, 3, RiskLevel::kNone, false},
    CommandSpec{"debug", "errors", "Read debugger errors and cross-check the on-disk game log", kDebugParts1Tools, 2, nullptr, 0, kDebugParts1Flags, 5, RiskLevel::kNone, false},
    CommandSpec{"debug", "output", "Read captured debugger stdout and stderr", kDebugParts2Tools, 1, nullptr, 0, kDebugParts2Flags, 4, RiskLevel::kNone, false},
    CommandSpec{"debug", "stack", "Read the debug stack and the running scene tree", kDebugParts3Tools, 2, nullptr, 0, kDebugParts3Flags, 3, RiskLevel::kNone, false},
    CommandSpec{"debug", "inspect", "Inspect live editor state", kDebugParts4Tools, 2, nullptr, 0, kDebugParts4Flags, 5, RiskLevel::kNone, false},
    CommandSpec{"debug", "trace", "Read the live trace context and local trace summary", kDebugParts5Tools, 1, nullptr, 0, kDebugParts5Flags, 4, RiskLevel::kNone, false},
    CommandSpec{"debug", "repro", "Orchestrate play, input, sampling, capture, and error collection", kDebugParts6Tools, 5, nullptr, 0, kDebugParts6Flags, 7, RiskLevel::kHigh, true},
    CommandSpec{"debug", "report", "Bundle evidence from status, errors, trace, and monitor into one report", kDebugParts7Tools, 4, nullptr, 0, kDebugParts7Flags, 6, RiskLevel::kNone, false},
    CommandSpec{"debug", "attach", "Attach to a running instance", kDebugParts8Tools, 1, kDebugParts8Positional, 1, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"debug", "eval", "Evaluate an expression in the editor", kDebugParts9Tools, 1, kDebugParts9Positional, 1, kDebugParts9Flags, 1, RiskLevel::kHigh, false},
};

inline constexpr std::size_t kDebugCommandCount = 10;

}  // namespace spec
}  // namespace cli
}  // namespace gda
