#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kProjectParts0Tools[] = {
    "project_list",
};
inline constexpr FlagSpec kProjectParts0Flags[] = {
    FlagSpec{"--all-projects", FlagType::kBoolean, FlagScope::kCommand, "Include projects without instances", nullptr, 0},
};

inline constexpr std::string_view kProjectParts1Tools[] = {
    "project_info",
};
inline constexpr PositionalSpec kProjectParts1Positional[] = {
    PositionalSpec{"dir", false, true, "Project directory"},
};

inline constexpr std::string_view kProjectParts2Tools[] = {
    "project_open",
};
inline constexpr PositionalSpec kProjectParts2Positional[] = {
    PositionalSpec{"dir", false, true, "Project directory"},
};
inline constexpr FlagSpec kProjectParts2Flags[] = {
    FlagSpec{"--godot", FlagType::kString, FlagScope::kCommand, "Explicit Godot executable", nullptr, 0},
};

inline constexpr CommandSpec kProjectCommands[] = {
    CommandSpec{"project", "list", "List known Godot projects", kProjectParts0Tools, 1, nullptr, 0, kProjectParts0Flags, 1, RiskLevel::kNone, false},
    CommandSpec{"project", "info", "Show project metadata", kProjectParts1Tools, 1, kProjectParts1Positional, 1, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"project", "open", "Open a project in an editor", kProjectParts2Tools, 1, kProjectParts2Positional, 1, kProjectParts2Flags, 1, RiskLevel::kLow, false},
};

inline constexpr std::size_t kProjectCommandCount = 3;

}  // namespace spec
}  // namespace cli
}  // namespace gda
