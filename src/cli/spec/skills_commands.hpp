#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kSkillsParts0Tools[] = {
    "skill_list",
};
inline constexpr FlagSpec kSkillsParts0Flags[] = {
    FlagSpec{"--offline", FlagType::kBoolean, FlagScope::kCommand, "Never use the network", nullptr, 0},
};

inline constexpr std::string_view kSkillsParts1Tools[] = {
    "skill_show",
};
inline constexpr PositionalSpec kSkillsParts1Positional[] = {
    PositionalSpec{"name", false, true, "Skill book name"},
};
inline constexpr FlagSpec kSkillsParts1Flags[] = {
    FlagSpec{"--skill-file", FlagType::kString, FlagScope::kCommand, "Auxiliary file path", nullptr, 0},
};

inline constexpr CommandSpec kSkillsCommands[] = {
    CommandSpec{"skills", "list", "List bundled skill books", kSkillsParts0Tools, 1, nullptr, 0, kSkillsParts0Flags, 1, RiskLevel::kNone, false},
    CommandSpec{"skills", "show", "Print one skill book", kSkillsParts1Tools, 1, kSkillsParts1Positional, 1, kSkillsParts1Flags, 1, RiskLevel::kNone, false},
};

inline constexpr std::size_t kSkillsCommandCount = 2;

}  // namespace spec
}  // namespace cli
}  // namespace gda
