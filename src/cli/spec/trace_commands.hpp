#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kTraceParts0Tools[] = {
    "trace_list",
};
inline constexpr FlagSpec kTraceParts0Flags[] = {
    FlagSpec{"--limit", FlagType::kNumber, FlagScope::kCommand, "Page size (0 = none)", nullptr, 0},
    FlagSpec{"--cursor", FlagType::kNumber, FlagScope::kCommand, "Event cursor offset", nullptr, 0},
};

inline constexpr std::string_view kTraceParts1Tools[] = {
    "trace_show",
};
inline constexpr PositionalSpec kTraceParts1Positional[] = {
    PositionalSpec{"id", false, true, "Trace id"},
};
inline constexpr FlagSpec kTraceParts1Flags[] = {
    FlagSpec{"--limit", FlagType::kNumber, FlagScope::kCommand, "Page size (0 = none)", nullptr, 0},
    FlagSpec{"--cursor", FlagType::kNumber, FlagScope::kCommand, "Event cursor offset", nullptr, 0},
};

inline constexpr std::string_view kTraceParts2Tools[] = {
    "trace_summary",
};

inline constexpr std::string_view kTraceParts3Tools[] = {
    "trace_slow",
};
inline constexpr FlagSpec kTraceParts3Flags[] = {
    FlagSpec{"--slow", FlagType::kNumber, FlagScope::kCommand, "Threshold in milliseconds", nullptr, 0},
    FlagSpec{"--limit", FlagType::kNumber, FlagScope::kCommand, "Page size (0 = none)", nullptr, 0},
    FlagSpec{"--cursor", FlagType::kNumber, FlagScope::kCommand, "Event cursor offset", nullptr, 0},
};

inline constexpr std::string_view kTraceParts4Tools[] = {
    "trace_failures",
};
inline constexpr FlagSpec kTraceParts4Flags[] = {
    FlagSpec{"--limit", FlagType::kNumber, FlagScope::kCommand, "Page size (0 = none)", nullptr, 0},
    FlagSpec{"--cursor", FlagType::kNumber, FlagScope::kCommand, "Event cursor offset", nullptr, 0},
};

inline constexpr std::string_view kTraceParts5Tools[] = {
    "trace_export",
};
inline constexpr FlagSpec kTraceParts5Flags[] = {
    FlagSpec{"--export-format", FlagType::kString, FlagScope::kCommand, "Export format: jsonl or otlp", nullptr, 0},
};

inline constexpr CommandSpec kTraceCommands[] = {
    CommandSpec{"trace", "list", "List recent trace events", kTraceParts0Tools, 1, nullptr, 0, kTraceParts0Flags, 2, RiskLevel::kNone, false},
    CommandSpec{"trace", "show", "Show all events of one trace", kTraceParts1Tools, 1, kTraceParts1Positional, 1, kTraceParts1Flags, 2, RiskLevel::kNone, false},
    CommandSpec{"trace", "summary", "Summarize latency and failures", kTraceParts2Tools, 1, nullptr, 0, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"trace", "slow", "List slow calls", kTraceParts3Tools, 1, nullptr, 0, kTraceParts3Flags, 3, RiskLevel::kNone, false},
    CommandSpec{"trace", "failures", "List failed calls", kTraceParts4Tools, 1, nullptr, 0, kTraceParts4Flags, 2, RiskLevel::kNone, false},
    CommandSpec{"trace", "export", "Export traces", kTraceParts5Tools, 1, nullptr, 0, kTraceParts5Flags, 1, RiskLevel::kNone, false},
};

inline constexpr std::size_t kTraceCommandCount = 6;

}  // namespace spec
}  // namespace cli
}  // namespace gda
