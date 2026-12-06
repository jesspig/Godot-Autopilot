#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kEditorParts0Tools[] = {
    "system_status",
};
inline constexpr FlagSpec kEditorParts0Flags[] = {
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kEditorParts1Tools[] = {
    "instance_list",
};
inline constexpr FlagSpec kEditorParts1Flags[] = {
    FlagSpec{"--all-projects", FlagType::kBoolean, FlagScope::kCommand, "Include projects with no running instance", nullptr, 0},
    FlagSpec{"--projects", FlagType::kBoolean, FlagScope::kCommand, "Aggregate entries by project", nullptr, 0},
    FlagSpec{"--stale", FlagType::kBoolean, FlagScope::kCommand, "Keep only non-live entries", nullptr, 0},
    FlagSpec{"--probe-port", FlagType::kString, FlagScope::kCommand, "Probe a specific port 1-65535", nullptr, 0},
};

inline constexpr std::string_view kEditorParts2Tools[] = {
    "editor_start",
};
inline constexpr FlagSpec kEditorParts2Flags[] = {
    FlagSpec{"--godot", FlagType::kString, FlagScope::kCommand, "Explicit Godot executable", nullptr, 0},
    FlagSpec{"--headless", FlagType::kBoolean, FlagScope::kCommand, "Start headless", nullptr, 0},
    FlagSpec{"--play", FlagType::kBoolean, FlagScope::kCommand, "Play the current scene when ready", nullptr, 0},
    FlagSpec{"--no-import", FlagType::kBoolean, FlagScope::kCommand, "Skip the asset import pre-step", nullptr, 0},
    FlagSpec{"--wait", FlagType::kString, FlagScope::kCommand, "Readiness wait in seconds", nullptr, 0},
    FlagSpec{"--probe-level", FlagType::kString, FlagScope::kCommand, "Liveness level: light or strict", nullptr, 0},
};

inline constexpr std::string_view kEditorParts3Tools[] = {
    "editor_stop",
};
inline constexpr PositionalSpec kEditorParts3Positional[] = {
    PositionalSpec{"id", false, false, "Instance id"},
};
inline constexpr std::string_view kEditorParts3Flag2Conflicts[] = {
    "--wait",
};
inline constexpr std::string_view kEditorParts3Flag4Conflicts[] = {
    "--force-stop",
};
inline constexpr FlagSpec kEditorParts3Flags[] = {
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
    FlagSpec{"--force-stop", FlagType::kBoolean, FlagScope::kCommand, "Force-stop the process", kEditorParts3Flag2Conflicts, 1},
    FlagSpec{"--force-any", FlagType::kBoolean, FlagScope::kCommand, "Confirm stopping without verifiable identity", nullptr, 0},
    FlagSpec{"--wait", FlagType::kString, FlagScope::kCommand, "Stop wait in seconds", kEditorParts3Flag4Conflicts, 1},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
};

inline constexpr std::string_view kEditorParts4Tools[] = {
    "editor_restart",
};
inline constexpr std::string_view kEditorParts4Flag0Conflicts[] = {
    "--wait",
};
inline constexpr std::string_view kEditorParts4Flag2Conflicts[] = {
    "--force-stop",
};
inline constexpr FlagSpec kEditorParts4Flags[] = {
    FlagSpec{"--force-stop", FlagType::kBoolean, FlagScope::kCommand, "Force-stop the process", kEditorParts4Flag0Conflicts, 1},
    FlagSpec{"--force-any", FlagType::kBoolean, FlagScope::kCommand, "Confirm stopping without verifiable identity", nullptr, 0},
    FlagSpec{"--wait", FlagType::kString, FlagScope::kCommand, "Stop wait in seconds", kEditorParts4Flag2Conflicts, 1},
    FlagSpec{"--no-import", FlagType::kBoolean, FlagScope::kCommand, "Skip the asset import pre-step", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kEditorParts5Tools[] = {
    "ping",
};
inline constexpr FlagSpec kEditorParts5Flags[] = {
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr CommandSpec kEditorCommands[] = {
    CommandSpec{"editor", "status", "Show native editor status", kEditorParts0Tools, 1, nullptr, 0, kEditorParts0Flags, 3, RiskLevel::kNone, false},
    CommandSpec{"editor", "list", "List running Godot instances", kEditorParts1Tools, 1, nullptr, 0, kEditorParts1Flags, 4, RiskLevel::kNone, false},
    CommandSpec{"editor", "start", "Start a Godot editor", kEditorParts2Tools, 1, nullptr, 0, kEditorParts2Flags, 6, RiskLevel::kNone, false},
    CommandSpec{"editor", "stop", "Stop a Godot editor", kEditorParts3Tools, 1, kEditorParts3Positional, 1, kEditorParts3Flags, 6, RiskLevel::kHigh, false},
    CommandSpec{"editor", "restart", "Restart a Godot editor with the same settings", kEditorParts4Tools, 1, nullptr, 0, kEditorParts4Flags, 7, RiskLevel::kHigh, false},
    CommandSpec{"editor", "ping", "Check native connectivity to a running editor", kEditorParts5Tools, 1, nullptr, 0, kEditorParts5Flags, 3, RiskLevel::kNone, false},
};

inline constexpr std::size_t kEditorCommandCount = 6;

}  // namespace spec
}  // namespace cli
}  // namespace gda
