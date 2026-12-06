#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kDocsParts0Tools[] = {
    "docs_sync",
};
inline constexpr FlagSpec kDocsParts0Flags[] = {
    FlagSpec{"--engine", FlagType::kString, FlagScope::kCommand, "Engine version bucket", nullptr, 0},
    FlagSpec{"--offline", FlagType::kBoolean, FlagScope::kCommand, "Never use the network", nullptr, 0},
};

inline constexpr std::string_view kDocsParts1Tools[] = {
    "docs_status",
};

inline constexpr std::string_view kDocsParts2Tools[] = {
    "docs_search",
};
inline constexpr PositionalSpec kDocsParts2Positional[] = {
    PositionalSpec{"query", false, true, "Search query"},
};
inline constexpr FlagSpec kDocsParts2Flags[] = {
    FlagSpec{"--kind", FlagType::kString, FlagScope::kCommand, "Result kind", nullptr, 0},
    FlagSpec{"--class", FlagType::kString, FlagScope::kCommand, "Restrict to one class", nullptr, 0},
    FlagSpec{"--engine", FlagType::kString, FlagScope::kCommand, "Engine version bucket", nullptr, 0},
};

inline constexpr std::string_view kDocsParts3Tools[] = {
    "docs_class",
};
inline constexpr PositionalSpec kDocsParts3Positional[] = {
    PositionalSpec{"name", false, true, "Class name"},
};
inline constexpr FlagSpec kDocsParts3Flags[] = {
    FlagSpec{"--section", FlagType::kString, FlagScope::kCommand, "Section to show", nullptr, 0},
    FlagSpec{"--member", FlagType::kString, FlagScope::kCommand, "Member filter", nullptr, 0},
    FlagSpec{"--full", FlagType::kBoolean, FlagScope::kCommand, "Include every section", nullptr, 0},
};

inline constexpr std::string_view kDocsParts4Tools[] = {
    "docs_member",
};
inline constexpr PositionalSpec kDocsParts4Positional[] = {
    PositionalSpec{"class", false, true, "Class name"},
    PositionalSpec{"name", false, true, "Member name"},
};
inline constexpr FlagSpec kDocsParts4Flags[] = {
    FlagSpec{"--kind", FlagType::kString, FlagScope::kCommand, "Member kind", nullptr, 0},
};

inline constexpr std::string_view kDocsParts5Tools[] = {
    "docs_clear",
};
inline constexpr std::string_view kDocsParts5Flag0Conflicts[] = {
    "--all-buckets",
};
inline constexpr std::string_view kDocsParts5Flag1Conflicts[] = {
    "--engine",
};
inline constexpr FlagSpec kDocsParts5Flags[] = {
    FlagSpec{"--engine", FlagType::kString, FlagScope::kCommand, "Remove one engine bucket", kDocsParts5Flag0Conflicts, 1},
    FlagSpec{"--all-buckets", FlagType::kBoolean, FlagScope::kCommand, "Remove every bucket", kDocsParts5Flag1Conflicts, 1},
    FlagSpec{"--force-clear", FlagType::kBoolean, FlagScope::kCommand, "Confirm removal", nullptr, 0},
};

inline constexpr CommandSpec kDocsCommands[] = {
    CommandSpec{"docs", "sync", "Export engine docs into the local cache", kDocsParts0Tools, 1, nullptr, 0, kDocsParts0Flags, 2, RiskLevel::kNone, false},
    CommandSpec{"docs", "status", "Show docs cache and engine pin state", kDocsParts1Tools, 1, nullptr, 0, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"docs", "search", "Search classes, members, and utilities", kDocsParts2Tools, 1, kDocsParts2Positional, 1, kDocsParts2Flags, 3, RiskLevel::kNone, false},
    CommandSpec{"docs", "class", "Show one engine class", kDocsParts3Tools, 1, kDocsParts3Positional, 1, kDocsParts3Flags, 3, RiskLevel::kNone, false},
    CommandSpec{"docs", "member", "Show one class member", kDocsParts4Tools, 1, kDocsParts4Positional, 2, kDocsParts4Flags, 1, RiskLevel::kNone, false},
    CommandSpec{"docs", "clear", "Remove cached docs", kDocsParts5Tools, 1, nullptr, 0, kDocsParts5Flags, 3, RiskLevel::kHigh, false},
};

inline constexpr std::size_t kDocsCommandCount = 6;

}  // namespace spec
}  // namespace cli
}  // namespace gda
