#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kToolParts0Tools[] = {
    "ping",
};

inline constexpr std::string_view kToolParts1Tools[] = {
    "tool_list",
};
inline constexpr FlagSpec kToolParts1Flags[] = {
    FlagSpec{"--category", FlagType::kString, FlagScope::kCommand, "Restrict by category", nullptr, 0},
    FlagSpec{"--tags", FlagType::kString, FlagScope::kCommand, "Restrict by tags", nullptr, 0},
    FlagSpec{"--offline", FlagType::kBoolean, FlagScope::kCommand, "Use the hash-verified offline catalog only", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kToolParts2Tools[] = {
    "tool_categories",
};
inline constexpr FlagSpec kToolParts2Flags[] = {
    FlagSpec{"--offline", FlagType::kBoolean, FlagScope::kCommand, "Use the hash-verified offline catalog only", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kToolParts3Tools[] = {
    "tool_search",
};
inline constexpr PositionalSpec kToolParts3Positional[] = {
    PositionalSpec{"query", false, true, "Search query"},
};
inline constexpr FlagSpec kToolParts3Flags[] = {
    FlagSpec{"--category", FlagType::kString, FlagScope::kCommand, "Restrict by category", nullptr, 0},
    FlagSpec{"--tags", FlagType::kString, FlagScope::kCommand, "Restrict by tags", nullptr, 0},
    FlagSpec{"--offline", FlagType::kBoolean, FlagScope::kCommand, "Use the hash-verified offline catalog only", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kToolParts4Tools[] = {
    "tool_describe",
};
inline constexpr PositionalSpec kToolParts4Positional[] = {
    PositionalSpec{"tool", false, true, "Tool name"},
};
inline constexpr FlagSpec kToolParts4Flags[] = {
    FlagSpec{"--offline", FlagType::kBoolean, FlagScope::kCommand, "Use the hash-verified offline catalog only", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kToolParts5Tools[] = {
    "tool_call",
};
inline constexpr PositionalSpec kToolParts5Positional[] = {
    PositionalSpec{"tool", false, true, "Tool name"},
};
inline constexpr std::string_view kToolParts5Flag0Conflicts[] = {
    "--args-file",
};
inline constexpr std::string_view kToolParts5Flag1Conflicts[] = {
    "--args",
};
inline constexpr FlagSpec kToolParts5Flags[] = {
    FlagSpec{"--args", FlagType::kString, FlagScope::kCommand, "Arguments as JSON", kToolParts5Flag0Conflicts, 1},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Arguments from a JSON file (- reads stdin)", kToolParts5Flag1Conflicts, 1},
    FlagSpec{"--progress", FlagType::kBoolean, FlagScope::kCommand, "Print progress diagnostics to stderr", nullptr, 0},
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm the shown tool/target/risk/argument summary", nullptr, 0},
    FlagSpec{"--call-wait", FlagType::kBoolean, FlagScope::kCommand, "Wait for the native job terminal state before returning", nullptr, 0},
    FlagSpec{"--timeout", FlagType::kString, FlagScope::kCommand, "Call timeout in seconds", nullptr, 0},
};

inline constexpr CommandSpec kToolCommands[] = {
    CommandSpec{"tool", "ping", "Check connectivity to the control plane", kToolParts0Tools, 1, nullptr, 0, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"tool", "list", "List canonical tools from the native catalog", kToolParts1Tools, 1, nullptr, 0, kToolParts1Flags, 6, RiskLevel::kNone, false},
    CommandSpec{"tool", "categories", "List tool categories", kToolParts2Tools, 1, nullptr, 0, kToolParts2Flags, 4, RiskLevel::kNone, false},
    CommandSpec{"tool", "search", "Search canonical tools", kToolParts3Tools, 1, kToolParts3Positional, 1, kToolParts3Flags, 6, RiskLevel::kNone, false},
    CommandSpec{"tool", "describe", "Show one tool schema and side effects", kToolParts4Tools, 1, kToolParts4Positional, 1, kToolParts4Flags, 4, RiskLevel::kNone, false},
    CommandSpec{"tool", "call", "Call any canonical tool", kToolParts5Tools, 1, kToolParts5Positional, 1, kToolParts5Flags, 6, RiskLevel::kHigh, false},
};

inline constexpr std::size_t kToolCommandCount = 6;

}  // namespace spec
}  // namespace cli
}  // namespace gda
