#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kTestParts0Tools[] = {
    "resource_query",
};

inline constexpr std::string_view kTestParts1Tools[] = {
    "run_gdscript_tests",
};
inline constexpr PositionalSpec kTestParts1Positional[] = {
    PositionalSpec{"suite", false, false, "Suite name"},
};
inline constexpr FlagSpec kTestParts1Flags[] = {
    FlagSpec{"--label", FlagType::kString, FlagScope::kCommand, "Only run cases carrying this label", nullptr, 0},
    FlagSpec{"--changed", FlagType::kBoolean, FlagScope::kCommand, "Only run cases touching changed files", nullptr, 0},
    FlagSpec{"--failed-first", FlagType::kBoolean, FlagScope::kCommand, "Run previously failed cases first", nullptr, 0},
    FlagSpec{"--shard", FlagType::kString, FlagScope::kCommand, "Shard selector: index/count", nullptr, 0},
    FlagSpec{"--retries", FlagType::kNumber, FlagScope::kCommand, "Retry count for failed cases", nullptr, 0},
    FlagSpec{"--junit", FlagType::kString, FlagScope::kCommand, "Write a JUnit XML report to this path", nullptr, 0},
    FlagSpec{"--coverage", FlagType::kBoolean, FlagScope::kCommand, "Include coverage data in the report", nullptr, 0},
    FlagSpec{"--detach", FlagType::kBoolean, FlagScope::kCommand, "Return the task id immediately and stream progress to stderr", nullptr, 0},
    FlagSpec{"--directory", FlagType::kString, FlagScope::kCommand, "Test directory", nullptr, 0},
    FlagSpec{"--pattern", FlagType::kString, FlagScope::kCommand, "File pattern", nullptr, 0},
    FlagSpec{"--timeout", FlagType::kString, FlagScope::kCommand, "Run timeout in seconds", nullptr, 0},
};

inline constexpr std::string_view kTestParts2Tools[] = {
    "run_gdscript_tests",
};
inline constexpr std::string_view kTestParts2Flag0Conflicts[] = {
    "--args-file",
};
inline constexpr std::string_view kTestParts2Flag1Conflicts[] = {
    "--source",
};
inline constexpr FlagSpec kTestParts2Flags[] = {
    FlagSpec{"--source", FlagType::kString, FlagScope::kCommand, "Inline test source", kTestParts2Flag0Conflicts, 1},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Test cases from a JSON file (use - for stdin)", kTestParts2Flag1Conflicts, 1},
    FlagSpec{"--label", FlagType::kString, FlagScope::kCommand, "Only run cases carrying this label", nullptr, 0},
    FlagSpec{"--changed", FlagType::kBoolean, FlagScope::kCommand, "Only run cases touching changed files", nullptr, 0},
    FlagSpec{"--failed-first", FlagType::kBoolean, FlagScope::kCommand, "Run previously failed cases first", nullptr, 0},
    FlagSpec{"--shard", FlagType::kString, FlagScope::kCommand, "Shard selector: index/count", nullptr, 0},
    FlagSpec{"--retries", FlagType::kNumber, FlagScope::kCommand, "Retry count for failed cases", nullptr, 0},
    FlagSpec{"--junit", FlagType::kString, FlagScope::kCommand, "Write a JUnit XML report to this path", nullptr, 0},
    FlagSpec{"--coverage", FlagType::kBoolean, FlagScope::kCommand, "Include coverage data in the report", nullptr, 0},
    FlagSpec{"--detach", FlagType::kBoolean, FlagScope::kCommand, "Return the task id immediately and stream progress to stderr", nullptr, 0},
    FlagSpec{"--timeout", FlagType::kString, FlagScope::kCommand, "Run timeout in seconds", nullptr, 0},
};

inline constexpr std::string_view kTestParts3Tools[] = {
    "game_input",
    "get_debugger_stream",
};
inline constexpr FlagSpec kTestParts3Flags[] = {
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Timeline arguments from a JSON file (use - for stdin)", nullptr, 0},
    FlagSpec{"--label", FlagType::kString, FlagScope::kCommand, "Scenario label", nullptr, 0},
    FlagSpec{"--retries", FlagType::kNumber, FlagScope::kCommand, "Retry count for the scenario", nullptr, 0},
    FlagSpec{"--junit", FlagType::kString, FlagScope::kCommand, "Write a JUnit XML report to this path", nullptr, 0},
    FlagSpec{"--coverage", FlagType::kBoolean, FlagScope::kCommand, "Include coverage data in the report", nullptr, 0},
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm the game runtime change", nullptr, 0},
    FlagSpec{"--detach", FlagType::kBoolean, FlagScope::kCommand, "Return the task id immediately and stream progress to stderr", nullptr, 0},
    FlagSpec{"--timeout", FlagType::kString, FlagScope::kCommand, "Execution timeout in seconds", nullptr, 0},
};

inline constexpr std::string_view kTestParts4Tools[] = {
    "get_game_state",
    "run_gdscript_tests",
};
inline constexpr FlagSpec kTestParts4Flags[] = {
    FlagSpec{"--interval", FlagType::kNumber, FlagScope::kCommand, "Polling interval in seconds", nullptr, 0},
    FlagSpec{"--junit", FlagType::kString, FlagScope::kCommand, "Write a JUnit XML report to this path", nullptr, 0},
    FlagSpec{"--coverage", FlagType::kBoolean, FlagScope::kCommand, "Include coverage data in the report", nullptr, 0},
    FlagSpec{"--detach", FlagType::kBoolean, FlagScope::kCommand, "Return the task id immediately and stream progress to stderr", nullptr, 0},
    FlagSpec{"--timeout", FlagType::kString, FlagScope::kCommand, "Watch timeout in seconds", nullptr, 0},
};

inline constexpr std::string_view kTestParts5Tools[] = {
    "run_gdscript_tests",
};
inline constexpr PositionalSpec kTestParts5Positional[] = {
    PositionalSpec{"id", false, true, "Run id"},
};

inline constexpr CommandSpec kTestCommands[] = {
    CommandSpec{"test", "list", "List test suites", kTestParts0Tools, 1, nullptr, 0, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"test", "run", "Run a test suite with labels, sharding, retries, and JUnit output", kTestParts1Tools, 1, kTestParts1Positional, 1, kTestParts1Flags, 11, RiskLevel::kNone, true},
    CommandSpec{"test", "script", "Run inline GDScript test cases", kTestParts2Tools, 1, nullptr, 0, kTestParts2Flags, 11, RiskLevel::kNone, true},
    CommandSpec{"test", "scenario", "Fire an input timeline and collect the resulting test evidence", kTestParts3Tools, 2, nullptr, 0, kTestParts3Flags, 8, RiskLevel::kHigh, true},
    CommandSpec{"test", "watch", "Poll game state and test results until the run finishes", kTestParts4Tools, 2, nullptr, 0, kTestParts4Flags, 5, RiskLevel::kNone, true},
    CommandSpec{"test", "status", "Show a test run", kTestParts5Tools, 1, kTestParts5Positional, 1, nullptr, 0, RiskLevel::kNone, false},
};

inline constexpr std::size_t kTestCommandCount = 6;

}  // namespace spec
}  // namespace cli
}  // namespace gda
