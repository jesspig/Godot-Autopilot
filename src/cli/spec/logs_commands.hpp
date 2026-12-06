#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kLogsParts0Tools[] = {
    "logs_read",
};
inline constexpr FlagSpec kLogsParts0Flags[] = {
    FlagSpec{"--tail", FlagType::kNumber, FlagScope::kCommand, "Number of trailing lines", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kLogsParts1Tools[] = {
    "logs_list",
};

inline constexpr std::string_view kLogsParts2Tools[] = {
    "os_file_text",
};
inline constexpr PositionalSpec kLogsParts2Positional[] = {
    PositionalSpec{"id", false, false, "Instance id"},
};
inline constexpr FlagSpec kLogsParts2Flags[] = {
    FlagSpec{"--tail", FlagType::kNumber, FlagScope::kCommand, "Number of trailing lines (0 = none)", nullptr, 0},
    FlagSpec{"--level", FlagType::kString, FlagScope::kCommand, "Minimum level: debug, info, warning, error", nullptr, 0},
    FlagSpec{"--source", FlagType::kString, FlagScope::kCommand, "Source substring filter", nullptr, 0},
    FlagSpec{"--since", FlagType::kString, FlagScope::kCommand, "ISO time or epoch-ms lower bound", nullptr, 0},
    FlagSpec{"--follow", FlagType::kBoolean, FlagScope::kCommand, "Keep polling for new lines", nullptr, 0},
    FlagSpec{"--interval", FlagType::kNumber, FlagScope::kCommand, "Follow polling interval in seconds", nullptr, 0},
    FlagSpec{"--export", FlagType::kString, FlagScope::kCommand, "Write the selected lines to a file", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kLogsParts3Tools[] = {
    "get_game_log_entries",
};
inline constexpr FlagSpec kLogsParts3Flags[] = {
    FlagSpec{"--limit", FlagType::kNumber, FlagScope::kCommand, "Maximum number of entries (0 = none)", nullptr, 0},
    FlagSpec{"--tail", FlagType::kNumber, FlagScope::kCommand, "Number of trailing lines (0 = none)", nullptr, 0},
    FlagSpec{"--level", FlagType::kString, FlagScope::kCommand, "Minimum level", nullptr, 0},
    FlagSpec{"--source", FlagType::kString, FlagScope::kCommand, "Source substring filter", nullptr, 0},
    FlagSpec{"--since", FlagType::kString, FlagScope::kCommand, "ISO time or epoch-ms lower bound", nullptr, 0},
    FlagSpec{"--follow", FlagType::kBoolean, FlagScope::kCommand, "Keep polling for new lines", nullptr, 0},
    FlagSpec{"--interval", FlagType::kNumber, FlagScope::kCommand, "Follow polling interval in seconds", nullptr, 0},
    FlagSpec{"--export", FlagType::kString, FlagScope::kCommand, "Write the selected lines to a file", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kLogsParts4Tools[] = {
    "get_plugin_log",
};
inline constexpr FlagSpec kLogsParts4Flags[] = {
    FlagSpec{"--limit", FlagType::kNumber, FlagScope::kCommand, "Maximum number of entries (0 = none)", nullptr, 0},
    FlagSpec{"--tail", FlagType::kNumber, FlagScope::kCommand, "Number of trailing lines (0 = none)", nullptr, 0},
    FlagSpec{"--level", FlagType::kString, FlagScope::kCommand, "Minimum level", nullptr, 0},
    FlagSpec{"--source", FlagType::kString, FlagScope::kCommand, "Source substring filter", nullptr, 0},
    FlagSpec{"--since", FlagType::kString, FlagScope::kCommand, "ISO time or epoch-ms lower bound", nullptr, 0},
    FlagSpec{"--follow", FlagType::kBoolean, FlagScope::kCommand, "Keep polling for new lines", nullptr, 0},
    FlagSpec{"--interval", FlagType::kNumber, FlagScope::kCommand, "Follow polling interval in seconds", nullptr, 0},
    FlagSpec{"--export", FlagType::kString, FlagScope::kCommand, "Write the selected lines to a file", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kLogsParts5Tools[] = {
    "os_file_text",
};
inline constexpr FlagSpec kLogsParts5Flags[] = {
    FlagSpec{"--tail", FlagType::kNumber, FlagScope::kCommand, "Number of trailing lines (0 = none)", nullptr, 0},
    FlagSpec{"--level", FlagType::kString, FlagScope::kCommand, "Minimum level", nullptr, 0},
    FlagSpec{"--source", FlagType::kString, FlagScope::kCommand, "Source substring filter", nullptr, 0},
    FlagSpec{"--since", FlagType::kString, FlagScope::kCommand, "ISO time or epoch-ms lower bound", nullptr, 0},
    FlagSpec{"--follow", FlagType::kBoolean, FlagScope::kCommand, "Keep polling for new lines", nullptr, 0},
    FlagSpec{"--interval", FlagType::kNumber, FlagScope::kCommand, "Follow polling interval in seconds", nullptr, 0},
    FlagSpec{"--export", FlagType::kString, FlagScope::kCommand, "Write the selected lines to a file", nullptr, 0},
};

inline constexpr CommandSpec kLogsCommands[] = {
    CommandSpec{"logs", "show", "Show an instance log", kLogsParts0Tools, 1, nullptr, 0, kLogsParts0Flags, 3, RiskLevel::kNone, false},
    CommandSpec{"logs", "list", "List log streams", kLogsParts1Tools, 1, nullptr, 0, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"logs", "editor", "Read the editor engine log with filtering and export", kLogsParts2Tools, 1, kLogsParts2Positional, 1, kLogsParts2Flags, 9, RiskLevel::kNone, false},
    CommandSpec{"logs", "game", "Read the on-disk game log through the native tool", kLogsParts3Tools, 1, nullptr, 0, kLogsParts3Flags, 11, RiskLevel::kNone, false},
    CommandSpec{"logs", "plugin", "Read plugin diagnostics", kLogsParts4Tools, 1, nullptr, 0, kLogsParts4Flags, 11, RiskLevel::kNone, false},
    CommandSpec{"logs", "cli", "Read CLI-side trace and log records", kLogsParts5Tools, 1, nullptr, 0, kLogsParts5Flags, 7, RiskLevel::kNone, false},
};

inline constexpr std::size_t kLogsCommandCount = 6;

}  // namespace spec
}  // namespace cli
}  // namespace gda
