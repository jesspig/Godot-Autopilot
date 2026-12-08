#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kScriptParts0Tools[] = {
    "get_editor_files",
};

inline constexpr std::string_view kScriptParts1Tools[] = {
    "os_file_text",
};
inline constexpr PositionalSpec kScriptParts1Positional[] = {
    PositionalSpec{"path", false, true, "Script path"},
};

inline constexpr std::string_view kScriptParts2Tools[] = {
    "create_script",
};
inline constexpr PositionalSpec kScriptParts2Positional[] = {
    PositionalSpec{"path", false, true, "Script path"},
};
inline constexpr FlagSpec kScriptParts2Flags[] = {
    FlagSpec{"--extends", FlagType::kString, FlagScope::kCommand, "Base class", nullptr, 0},
    FlagSpec{"--source", FlagType::kString, FlagScope::kCommand, "Script source", nullptr, 0},
};

inline constexpr std::string_view kScriptParts3Tools[] = {
    "resource_file",
};
inline constexpr PositionalSpec kScriptParts3Positional[] = {
    PositionalSpec{"path", false, true, "Script path"},
};
inline constexpr FlagSpec kScriptParts3Flags[] = {
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm deletion", nullptr, 0},
};

inline constexpr std::string_view kScriptParts4Tools[] = {
    "patch_script",
};
inline constexpr FlagSpec kScriptParts4Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Script path", nullptr, 0},
    FlagSpec{"--dry-run", FlagType::kBoolean, FlagScope::kCommand, "Validate and compile without writing", nullptr, 0},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Patch arguments from a JSON file (use - for stdin)", nullptr, 0},
};

inline constexpr std::string_view kScriptParts5Tools[] = {
    "patch_script",
};
inline constexpr FlagSpec kScriptParts5Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Script path", nullptr, 0},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Patch arguments from a JSON file (use - for stdin)", nullptr, 0},
};

inline constexpr std::string_view kScriptParts6Tools[] = {
    "attach_script_to_node",
};
inline constexpr FlagSpec kScriptParts6Flags[] = {
    FlagSpec{"--node", FlagType::kString, FlagScope::kCommand, "Node path", nullptr, 0},
    FlagSpec{"--script", FlagType::kString, FlagScope::kCommand, "Script path", nullptr, 0},
};

inline constexpr std::string_view kScriptParts7Tools[] = {
    "execute_script",
};
inline constexpr std::string_view kScriptParts7Flag0Conflicts[] = {
    "--args-file",
};
inline constexpr std::string_view kScriptParts7Flag1Conflicts[] = {
    "--source",
};
inline constexpr FlagSpec kScriptParts7Flags[] = {
    FlagSpec{"--source", FlagType::kString, FlagScope::kCommand, "GDScript source", kScriptParts7Flag0Conflicts, 1},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Execution arguments from a JSON file (use - for stdin)", kScriptParts7Flag1Conflicts, 1},
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm this high-risk execution", nullptr, 0},
};

inline constexpr std::string_view kScriptParts8Tools[] = {
    "reload_script",
};
inline constexpr FlagSpec kScriptParts8Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Script path", nullptr, 0},
    FlagSpec{"--keep-state", FlagType::kBoolean, FlagScope::kCommand, "Keep static state", nullptr, 0},
};

inline constexpr std::string_view kScriptParts9Tools[] = {
    "run_gdscript_tests",
};
inline constexpr FlagSpec kScriptParts9Flags[] = {
    FlagSpec{"--directory", FlagType::kString, FlagScope::kCommand, "Test directory", nullptr, 0},
    FlagSpec{"--pattern", FlagType::kString, FlagScope::kCommand, "File pattern", nullptr, 0},
    FlagSpec{"--timeout", FlagType::kString, FlagScope::kCommand, "Test timeout in seconds", nullptr, 0},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Test cases from a JSON file (use - for stdin)", nullptr, 0},
};

inline constexpr CommandSpec kScriptCommands[] = {
    CommandSpec{"script", "list", "List project scripts", kScriptParts0Tools, 1, nullptr, 0, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"script", "read", "Read a project script", kScriptParts1Tools, 1, kScriptParts1Positional, 1, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"script", "create", "Create a project script", kScriptParts2Tools, 1, kScriptParts2Positional, 1, kScriptParts2Flags, 2, RiskLevel::kLow, false},
    CommandSpec{"script", "delete", "Delete a project script", kScriptParts3Tools, 1, kScriptParts3Positional, 1, kScriptParts3Flags, 1, RiskLevel::kHigh, false},
    CommandSpec{"script", "patch", "Patch a project script and compile it", kScriptParts4Tools, 1, nullptr, 0, kScriptParts4Flags, 3, RiskLevel::kLow, false},
    CommandSpec{"script", "compile", "Compile-check a script without writing it", kScriptParts5Tools, 1, nullptr, 0, kScriptParts5Flags, 2, RiskLevel::kNone, false},
    CommandSpec{"script", "attach", "Attach a script to a scene node", kScriptParts6Tools, 1, nullptr, 0, kScriptParts6Flags, 2, RiskLevel::kLow, false},
    CommandSpec{"script", "exec", "Run GDScript synchronously in the editor", kScriptParts7Tools, 1, nullptr, 0, kScriptParts7Flags, 3, RiskLevel::kHigh, false},
    CommandSpec{"script", "reload", "Reload a script from disk", kScriptParts8Tools, 1, nullptr, 0, kScriptParts8Flags, 2, RiskLevel::kLow, false},
    CommandSpec{"script", "test", "Run inline or file-based GDScript tests", kScriptParts9Tools, 1, nullptr, 0, kScriptParts9Flags, 4, RiskLevel::kNone, false},
};

inline constexpr std::size_t kScriptCommandCount = 10;

}  // namespace spec
}  // namespace cli
}  // namespace gda
