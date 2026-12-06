#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kShellParts0Tools[] = {
    "shell_run",
};
inline constexpr PositionalSpec kShellParts0Positional[] = {
    PositionalSpec{"command", false, false, "Command to execute"},
};
inline constexpr FlagSpec kShellParts0Flags[] = {
    FlagSpec{"--timeout", FlagType::kString, FlagScope::kCommand, "Command timeout in seconds", nullptr, 0},
    FlagSpec{"--protocol", FlagType::kString, FlagScope::kCommand, "Shell protocol: ndjson", nullptr, 0},
};

inline constexpr CommandSpec kShellCommands[] = {
    CommandSpec{"shell", "run", "Run a shell session", kShellParts0Tools, 1, kShellParts0Positional, 1, kShellParts0Flags, 2, RiskLevel::kHigh, true},
};

inline constexpr std::size_t kShellCommandCount = 1;

}  // namespace spec
}  // namespace cli
}  // namespace gda
