#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kCacheParts0Tools[] = {
    "cache_list",
};

inline constexpr std::string_view kCacheParts1Tools[] = {
    "cache_info",
};

inline constexpr std::string_view kCacheParts2Tools[] = {
    "cache_clear",
};
inline constexpr FlagSpec kCacheParts2Flags[] = {
    FlagSpec{"--force-clear", FlagType::kBoolean, FlagScope::kCommand, "Confirm removal", nullptr, 0},
};

inline constexpr CommandSpec kCacheCommands[] = {
    CommandSpec{"cache", "list", "List cache manifests", kCacheParts0Tools, 1, nullptr, 0, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"cache", "info", "Show cache root, count, and size", kCacheParts1Tools, 1, nullptr, 0, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"cache", "clear", "Remove old cache entries", kCacheParts2Tools, 1, nullptr, 0, kCacheParts2Flags, 1, RiskLevel::kHigh, false},
};

inline constexpr std::size_t kCacheCommandCount = 3;

}  // namespace spec
}  // namespace cli
}  // namespace gda
