#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kSceneParts0Tools[] = {
    "get_editor_state",
};

inline constexpr std::string_view kSceneParts1Tools[] = {
    "editor_scene_control",
};
inline constexpr PositionalSpec kSceneParts1Positional[] = {
    PositionalSpec{"path", false, false, "Scene path"},
};
inline constexpr FlagSpec kSceneParts1Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Scene path", nullptr, 0},
};

inline constexpr std::string_view kSceneParts2Tools[] = {
    "create_scene_node",
};
inline constexpr PositionalSpec kSceneParts2Positional[] = {
    PositionalSpec{"node", false, false, "Node type"},
};
inline constexpr FlagSpec kSceneParts2Flags[] = {
    FlagSpec{"--type", FlagType::kString, FlagScope::kCommand, "Node type", nullptr, 0},
    FlagSpec{"--parent", FlagType::kString, FlagScope::kCommand, "Parent node path", nullptr, 0},
};

inline constexpr std::string_view kSceneParts3Tools[] = {
    "save_editor_scene",
};
inline constexpr FlagSpec kSceneParts3Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Explicit save path", nullptr, 0},
};

inline constexpr std::string_view kSceneParts4Tools[] = {
    "get_scene_tree",
};
inline constexpr FlagSpec kSceneParts4Flags[] = {
    FlagSpec{"--max-depth", FlagType::kNumber, FlagScope::kCommand, "Maximum tree depth (-1 for unlimited)", nullptr, 0},
    FlagSpec{"--pattern", FlagType::kString, FlagScope::kCommand, "Filter descendants by path pattern", nullptr, 0},
    FlagSpec{"--type", FlagType::kString, FlagScope::kCommand, "Filter descendants by node type", nullptr, 0},
    FlagSpec{"--group", FlagType::kString, FlagScope::kCommand, "Filter descendants by group", nullptr, 0},
    FlagSpec{"--include-properties", FlagType::kBoolean, FlagScope::kCommand, "Include filtered properties per node", nullptr, 0},
    FlagSpec{"--include-groups", FlagType::kBoolean, FlagScope::kCommand, "Include group membership", nullptr, 0},
    FlagSpec{"--include-hash", FlagType::kBoolean, FlagScope::kCommand, "Include FNV-1a hashes of node paths", nullptr, 0},
};

inline constexpr std::string_view kSceneParts5Tools[] = {
    "create_scene_node",
};
inline constexpr std::string_view kSceneParts5Flag4Conflicts[] = {
    "--props",
};
inline constexpr FlagSpec kSceneParts5Flags[] = {
    FlagSpec{"--type", FlagType::kString, FlagScope::kCommand, "Node type", nullptr, 0},
    FlagSpec{"--name", FlagType::kString, FlagScope::kCommand, "Node name", nullptr, 0},
    FlagSpec{"--parent", FlagType::kString, FlagScope::kCommand, "Parent node path", nullptr, 0},
    FlagSpec{"--props", FlagType::kString, FlagScope::kCommand, "Node properties as JSON", nullptr, 0},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Node properties from a JSON file (use - for stdin)", kSceneParts5Flag4Conflicts, 1},
};

inline constexpr std::string_view kSceneParts6Tools[] = {
    "property_set",
};
inline constexpr std::string_view kSceneParts6Flag2Conflicts[] = {
    "--args-file",
};
inline constexpr std::string_view kSceneParts6Flag4Conflicts[] = {
    "--value",
};
inline constexpr FlagSpec kSceneParts6Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Node path", nullptr, 0},
    FlagSpec{"--property", FlagType::kString, FlagScope::kCommand, "Property name", nullptr, 0},
    FlagSpec{"--value", FlagType::kString, FlagScope::kCommand, "Property value as JSON", kSceneParts6Flag2Conflicts, 1},
    FlagSpec{"--type-hint", FlagType::kString, FlagScope::kCommand, "Explicit Variant type hint", nullptr, 0},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Properties from a JSON file (use - for stdin)", kSceneParts6Flag4Conflicts, 1},
};

inline constexpr std::string_view kSceneParts7Tools[] = {
    "signal_connect",
    "signal_disconnect",
};
inline constexpr FlagSpec kSceneParts7Flags[] = {
    FlagSpec{"--from", FlagType::kString, FlagScope::kCommand, "Source node path", nullptr, 0},
    FlagSpec{"--signal", FlagType::kString, FlagScope::kCommand, "Signal name", nullptr, 0},
    FlagSpec{"--to", FlagType::kString, FlagScope::kCommand, "Target node path", nullptr, 0},
    FlagSpec{"--method", FlagType::kString, FlagScope::kCommand, "Target method", nullptr, 0},
    FlagSpec{"--disconnect", FlagType::kBoolean, FlagScope::kCommand, "Disconnect instead of connect", nullptr, 0},
    FlagSpec{"--no-persist", FlagType::kBoolean, FlagScope::kCommand, "Do not persist the connection", nullptr, 0},
};

inline constexpr std::string_view kSceneParts8Tools[] = {
    "get_scene_tree",
};
inline constexpr FlagSpec kSceneParts8Flags[] = {
    FlagSpec{"--max-depth", FlagType::kNumber, FlagScope::kCommand, "Maximum tree depth (-1 for unlimited)", nullptr, 0},
    FlagSpec{"--pattern", FlagType::kString, FlagScope::kCommand, "Filter by path pattern", nullptr, 0},
};

inline constexpr std::string_view kSceneParts9Tools[] = {
    "get_scene_tree",
};
inline constexpr FlagSpec kSceneParts9Flags[] = {
    FlagSpec{"--max-depth", FlagType::kNumber, FlagScope::kCommand, "Maximum tree depth (-1 for unlimited)", nullptr, 0},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Extra arguments from a JSON file (use - for stdin)", nullptr, 0},
};

inline constexpr CommandSpec kSceneCommands[] = {
    CommandSpec{"scene", "list", "List open scenes", kSceneParts0Tools, 1, nullptr, 0, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"scene", "open", "Open a scene in the editor", kSceneParts1Tools, 1, kSceneParts1Positional, 1, kSceneParts1Flags, 1, RiskLevel::kLow, false},
    CommandSpec{"scene", "add", "Add a node to a scene", kSceneParts2Tools, 1, kSceneParts2Positional, 1, kSceneParts2Flags, 2, RiskLevel::kLow, false},
    CommandSpec{"scene", "save", "Save the current scene", kSceneParts3Tools, 1, nullptr, 0, kSceneParts3Flags, 1, RiskLevel::kLow, false},
    CommandSpec{"scene", "tree", "Read the edited scene tree", kSceneParts4Tools, 1, nullptr, 0, kSceneParts4Flags, 7, RiskLevel::kNone, false},
    CommandSpec{"scene", "node", "Create a node in the edited scene", kSceneParts5Tools, 1, nullptr, 0, kSceneParts5Flags, 5, RiskLevel::kLow, false},
    CommandSpec{"scene", "property", "Set one property on a scene node", kSceneParts6Tools, 1, nullptr, 0, kSceneParts6Flags, 5, RiskLevel::kLow, false},
    CommandSpec{"scene", "signal", "Connect or disconnect a scene signal", kSceneParts7Tools, 2, nullptr, 0, kSceneParts7Flags, 6, RiskLevel::kLow, false},
    CommandSpec{"scene", "verify", "Compare the edited scene tree with its saved file", kSceneParts8Tools, 1, nullptr, 0, kSceneParts8Flags, 2, RiskLevel::kNone, false},
    CommandSpec{"scene", "diff", "Report scene tree differences with path hashes", kSceneParts9Tools, 1, nullptr, 0, kSceneParts9Flags, 2, RiskLevel::kNone, false},
};

inline constexpr std::size_t kSceneCommandCount = 10;

}  // namespace spec
}  // namespace cli
}  // namespace gda
