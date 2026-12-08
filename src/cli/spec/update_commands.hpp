#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kUpdateParts0Tools[] = {
    "update_check",
};
inline constexpr FlagSpec kUpdateParts0Flags[] = {
    FlagSpec{"--offline", FlagType::kBoolean, FlagScope::kCommand, "Never use the network", nullptr, 0},
};

inline constexpr std::string_view kUpdateParts1Tools[] = {
    "update_run",
};
inline constexpr PositionalSpec kUpdateParts1Positional[] = {
    PositionalSpec{"target", false, true, "Update target: cli, skills, plugin, or all"},
};
inline constexpr FlagSpec kUpdateParts1Flags[] = {
    FlagSpec{"--check", FlagType::kBoolean, FlagScope::kCommand, "Report status without applying", nullptr, 0},
    FlagSpec{"--force-install", FlagType::kBoolean, FlagScope::kCommand, "Force the update", nullptr, 0},
};

inline constexpr CommandSpec kUpdateCommands[] = {
    CommandSpec{"update", "check", "Check for available updates", kUpdateParts0Tools, 1, nullptr, 0, kUpdateParts0Flags, 1, RiskLevel::kNone, false},
    CommandSpec{"update", "run", "Update cli, skills, plugin, or all", kUpdateParts1Tools, 1, kUpdateParts1Positional, 1, kUpdateParts1Flags, 2, RiskLevel::kHigh, false},
};

inline constexpr std::size_t kUpdateCommandCount = 2;

}  // namespace spec
}  // namespace cli
}  // namespace gda
