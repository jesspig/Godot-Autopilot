#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kInstallParts0Tools[] = {
    "skill_install",
};
inline constexpr FlagSpec kInstallParts0Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Install target directory", nullptr, 0},
    FlagSpec{"--prune", FlagType::kBoolean, FlagScope::kCommand, "Remove retired books", nullptr, 0},
};

inline constexpr std::string_view kInstallParts1Tools[] = {
    "plugin_install",
};
inline constexpr PositionalSpec kInstallParts1Positional[] = {
    PositionalSpec{"dir", false, false, "Project directory"},
};
inline constexpr FlagSpec kInstallParts1Flags[] = {
    FlagSpec{"--with-csharp-runtime", FlagType::kBoolean, FlagScope::kCommand, "Add the C# runtime autoload", nullptr, 0},
};

inline constexpr CommandSpec kInstallCommands[] = {
    CommandSpec{"install", "skills", "Install skill books", kInstallParts0Tools, 1, nullptr, 0, kInstallParts0Flags, 2, RiskLevel::kHigh, false},
    CommandSpec{"install", "plugin", "Install the Godot addon", kInstallParts1Tools, 1, kInstallParts1Positional, 1, kInstallParts1Flags, 1, RiskLevel::kHigh, false},
};

inline constexpr std::size_t kInstallCommandCount = 2;

}  // namespace spec
}  // namespace cli
}  // namespace gda
