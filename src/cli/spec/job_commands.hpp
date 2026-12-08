#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kJobParts0Tools[] = {
    "task.list",
};
inline constexpr FlagSpec kJobParts0Flags[] = {
    FlagSpec{"--generation", FlagType::kNumber, FlagScope::kCommand, "Only show one generation", nullptr, 0},
};

inline constexpr std::string_view kJobParts1Tools[] = {
    "task.get",
};
inline constexpr PositionalSpec kJobParts1Positional[] = {
    PositionalSpec{"id", false, true, "Job id"},
};
inline constexpr FlagSpec kJobParts1Flags[] = {
    FlagSpec{"--generation", FlagType::kNumber, FlagScope::kCommand, "Binding generation", nullptr, 0},
};

inline constexpr std::string_view kJobParts2Tools[] = {
    "task.get",
};
inline constexpr PositionalSpec kJobParts2Positional[] = {
    PositionalSpec{"id", false, true, "Job id"},
};
inline constexpr FlagSpec kJobParts2Flags[] = {
    FlagSpec{"--generation", FlagType::kNumber, FlagScope::kCommand, "Binding generation", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kJobParts3Tools[] = {
    "task.get",
};
inline constexpr PositionalSpec kJobParts3Positional[] = {
    PositionalSpec{"id", false, true, "Job id"},
};
inline constexpr FlagSpec kJobParts3Flags[] = {
    FlagSpec{"--timeout", FlagType::kString, FlagScope::kCommand, "Wait timeout in seconds", nullptr, 0},
    FlagSpec{"--generation", FlagType::kNumber, FlagScope::kCommand, "Binding generation", nullptr, 0},
    FlagSpec{"--retries", FlagType::kNumber, FlagScope::kCommand, "Reconnect attempts after a dropped read", nullptr, 0},
    FlagSpec{"--progress", FlagType::kBoolean, FlagScope::kCommand, "Write NDJSON progress lines to stderr", nullptr, 0},
    FlagSpec{"--detach", FlagType::kBoolean, FlagScope::kCommand, "Return the task id immediately and stream progress to stderr", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kJobParts4Tools[] = {
    "task.cancel",
};
inline constexpr PositionalSpec kJobParts4Positional[] = {
    PositionalSpec{"id", false, true, "Job id"},
};
inline constexpr FlagSpec kJobParts4Flags[] = {
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm cancellation", nullptr, 0},
    FlagSpec{"--generation", FlagType::kNumber, FlagScope::kCommand, "Binding generation", nullptr, 0},
    FlagSpec{"--reason", FlagType::kString, FlagScope::kCommand, "Cancellation reason", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kJobParts5Tools[] = {
    "events.subscribe",
    "events.resume",
};
inline constexpr PositionalSpec kJobParts5Positional[] = {
    PositionalSpec{"id", false, false, "Job id"},
};
inline constexpr FlagSpec kJobParts5Flags[] = {
    FlagSpec{"--task-id", FlagType::kString, FlagScope::kCommand, "Task id filter", nullptr, 0},
    FlagSpec{"--cursor", FlagType::kNumber, FlagScope::kCommand, "Event cursor (0 = from the beginning)", nullptr, 0},
    FlagSpec{"--limit", FlagType::kNumber, FlagScope::kCommand, "Maximum events per page (0 = none)", nullptr, 0},
    FlagSpec{"--event-type", FlagType::kString, FlagScope::kCommand, "Event type filter", nullptr, 0},
    FlagSpec{"--detach", FlagType::kBoolean, FlagScope::kCommand, "Fetch one page and return immediately", nullptr, 0},
    FlagSpec{"--id", FlagType::kString, FlagScope::kCommand, "Target instance id", nullptr, 0},
    FlagSpec{"--socket", FlagType::kString, FlagScope::kCommand, "Target native IPC socket", nullptr, 0},
    FlagSpec{"--project", FlagType::kString, FlagScope::kCommand, "Target project directory", nullptr, 0},
};

inline constexpr std::string_view kJobParts6Tools[] = {
    "job_clean",
};
inline constexpr FlagSpec kJobParts6Flags[] = {
    FlagSpec{"--force-clear", FlagType::kBoolean, FlagScope::kCommand, "Confirm removal", nullptr, 0},
};

inline constexpr CommandSpec kJobCommands[] = {
    CommandSpec{"job", "list", "List jobs", kJobParts0Tools, 1, nullptr, 0, kJobParts0Flags, 1, RiskLevel::kNone, false},
    CommandSpec{"job", "get", "Get one job", kJobParts1Tools, 1, kJobParts1Positional, 1, kJobParts1Flags, 1, RiskLevel::kNone, false},
    CommandSpec{"job", "status", "Show one job with instance and generation binding", kJobParts2Tools, 1, kJobParts2Positional, 1, kJobParts2Flags, 4, RiskLevel::kNone, false},
    CommandSpec{"job", "wait", "Wait for a job to finish with reconnect and preserved terminal state", kJobParts3Tools, 1, kJobParts3Positional, 1, kJobParts3Flags, 8, RiskLevel::kNone, true},
    CommandSpec{"job", "cancel", "Cancel a job and report the actual cancel stage", kJobParts4Tools, 1, kJobParts4Positional, 1, kJobParts4Flags, 6, RiskLevel::kHigh, false},
    CommandSpec{"job", "logs", "Resume job events from an event cursor", kJobParts5Tools, 2, kJobParts5Positional, 1, kJobParts5Flags, 8, RiskLevel::kNone, false},
    CommandSpec{"job", "clean", "Remove terminal jobs", kJobParts6Tools, 1, nullptr, 0, kJobParts6Flags, 1, RiskLevel::kHigh, false},
};

inline constexpr std::size_t kJobCommandCount = 7;

}  // namespace spec
}  // namespace cli
}  // namespace gda
