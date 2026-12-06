#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kMonitorParts0Tools[] = {
    "game_monitor",
};
inline constexpr FlagSpec kMonitorParts0Flags[] = {
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kMonitorParts1Tools[] = {
    "game_monitor",
};
inline constexpr FlagSpec kMonitorParts1Flags[] = {
    FlagSpec{"--limit", FlagType::kNumber, FlagScope::kCommand, "Page size (0 = none)", nullptr, 0},
    FlagSpec{"--cursor", FlagType::kNumber, FlagScope::kCommand, "Session cursor offset", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kMonitorParts2Tools[] = {
    "game_monitor",
};
inline constexpr PositionalSpec kMonitorParts2Positional[] = {
    PositionalSpec{"id", false, false, "Session id"},
};
inline constexpr FlagSpec kMonitorParts2Flags[] = {
    FlagSpec{"--input-file", FlagType::kString, FlagScope::kCommand, "Offline JSONL path", nullptr, 0},
    FlagSpec{"--slow", FlagType::kNumber, FlagScope::kCommand, "Slow frame threshold in ms", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kMonitorParts3Tools[] = {
    "game_monitor",
};
inline constexpr PositionalSpec kMonitorParts3Positional[] = {
    PositionalSpec{"id", false, true, "Session id"},
};
inline constexpr FlagSpec kMonitorParts3Flags[] = {
    FlagSpec{"--image", FlagType::kString, FlagScope::kCommand, "Attach a PNG evidence image", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr CommandSpec kMonitorCommands[] = {
    CommandSpec{"monitor", "status", "Show monitor scope and recording directory", kMonitorParts0Tools, 1, nullptr, 0, kMonitorParts0Flags, 3, RiskLevel::kNone, false},
    CommandSpec{"monitor", "sessions", "List recorded monitor sessions", kMonitorParts1Tools, 1, nullptr, 0, kMonitorParts1Flags, 5, RiskLevel::kNone, false},
    CommandSpec{"monitor", "report", "Analyze one monitor session", kMonitorParts2Tools, 1, kMonitorParts2Positional, 1, kMonitorParts2Flags, 5, RiskLevel::kNone, false},
    CommandSpec{"monitor", "export", "Copy a monitor session into GDA home", kMonitorParts3Tools, 1, kMonitorParts3Positional, 1, kMonitorParts3Flags, 4, RiskLevel::kNone, false},
};

inline constexpr std::size_t kMonitorCommandCount = 4;

}  // namespace spec
}  // namespace cli
}  // namespace gda
