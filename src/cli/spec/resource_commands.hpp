#pragma once

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr std::string_view kResourceParts0Tools[] = {
    "resource_query",
};

inline constexpr std::string_view kResourceParts1Tools[] = {
    "resource_query",
};

inline constexpr std::string_view kResourceParts2Tools[] = {
    "resource_load",
};
inline constexpr PositionalSpec kResourceParts2Positional[] = {
    PositionalSpec{"uri", false, true, "Resource uri"},
};
inline constexpr FlagSpec kResourceParts2Flags[] = {
    FlagSpec{"--save", FlagType::kString, FlagScope::kCommand, "Write blobs to a directory", nullptr, 0},
};

inline constexpr std::string_view kResourceParts3Tools[] = {
    "resource_query",
};
inline constexpr PositionalSpec kResourceParts3Positional[] = {
    PositionalSpec{"uri", false, true, "Resource uri"},
};
inline constexpr FlagSpec kResourceParts3Flags[] = {
    FlagSpec{"--interval", FlagType::kNumber, FlagScope::kCommand, "Polling interval in seconds", nullptr, 0},
};

inline constexpr std::string_view kResourceParts4Tools[] = {
    "resource_query",
};
inline constexpr FlagSpec kResourceParts4Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Resource path", nullptr, 0},
    FlagSpec{"--uid", FlagType::kString, FlagScope::kCommand, "Resource uid", nullptr, 0},
};

inline constexpr std::string_view kResourceParts5Tools[] = {
    "resource_property",
};
inline constexpr FlagSpec kResourceParts5Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Resource path", nullptr, 0},
    FlagSpec{"--name", FlagType::kString, FlagScope::kCommand, "Registered memory name", nullptr, 0},
    FlagSpec{"--property", FlagType::kString, FlagScope::kCommand, "Property name", nullptr, 0},
};

inline constexpr std::string_view kResourceParts6Tools[] = {
    "resource_property",
};
inline constexpr std::string_view kResourceParts6Flag3Conflicts[] = {
    "--args-file",
};
inline constexpr std::string_view kResourceParts6Flag4Conflicts[] = {
    "--value",
};
inline constexpr FlagSpec kResourceParts6Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Resource path", nullptr, 0},
    FlagSpec{"--name", FlagType::kString, FlagScope::kCommand, "Registered memory name", nullptr, 0},
    FlagSpec{"--property", FlagType::kString, FlagScope::kCommand, "Property name", nullptr, 0},
    FlagSpec{"--value", FlagType::kString, FlagScope::kCommand, "Value as JSON", kResourceParts6Flag3Conflicts, 1},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Arguments from a JSON file (use - for stdin)", kResourceParts6Flag4Conflicts, 1},
};

inline constexpr std::string_view kResourceParts7Tools[] = {
    "resource_save",
};
inline constexpr FlagSpec kResourceParts7Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Resource path", nullptr, 0},
    FlagSpec{"--name", FlagType::kString, FlagScope::kCommand, "Registered memory name", nullptr, 0},
    FlagSpec{"--object-id", FlagType::kString, FlagScope::kCommand, "Object id", nullptr, 0},
    FlagSpec{"--dest", FlagType::kString, FlagScope::kCommand, "Destination path", nullptr, 0},
};

inline constexpr std::string_view kResourceParts8Tools[] = {
    "resource_import",
};
inline constexpr FlagSpec kResourceParts8Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Asset path", nullptr, 0},
    FlagSpec{"--args-file", FlagType::kString, FlagScope::kCommand, "Asset paths from a JSON file (use - for stdin)", nullptr, 0},
};

inline constexpr std::string_view kResourceParts9Tools[] = {
    "resource_file",
};
inline constexpr FlagSpec kResourceParts9Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Resource path", nullptr, 0},
    FlagSpec{"--to", FlagType::kString, FlagScope::kCommand, "New path", nullptr, 0},
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm the rename", nullptr, 0},
};

inline constexpr std::string_view kResourceParts10Tools[] = {
    "resource_file",
};
inline constexpr FlagSpec kResourceParts10Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Resource path", nullptr, 0},
    FlagSpec{"--to", FlagType::kString, FlagScope::kCommand, "New directory", nullptr, 0},
    FlagSpec{"--confirm", FlagType::kBoolean, FlagScope::kCommand, "Confirm the move", nullptr, 0},
};

inline constexpr std::string_view kResourceParts11Tools[] = {
    "resource_query",
};
inline constexpr FlagSpec kResourceParts11Flags[] = {
    FlagSpec{"--path", FlagType::kString, FlagScope::kCommand, "Resource path", nullptr, 0},
    FlagSpec{"--uid", FlagType::kString, FlagScope::kCommand, "Resource uid", nullptr, 0},
    FlagSpec{"--class", FlagType::kString, FlagScope::kCommand, "Resource class name", nullptr, 0},
};

inline constexpr CommandSpec kResourceCommands[] = {
    CommandSpec{"resource", "list", "List project resources", kResourceParts0Tools, 1, nullptr, 0, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"resource", "templates", "List resource templates", kResourceParts1Tools, 1, nullptr, 0, nullptr, 0, RiskLevel::kNone, false},
    CommandSpec{"resource", "read", "Read one resource", kResourceParts2Tools, 1, kResourceParts2Positional, 1, kResourceParts2Flags, 1, RiskLevel::kNone, false},
    CommandSpec{"resource", "watch", "Poll a resource and print changes", kResourceParts3Tools, 1, kResourceParts3Positional, 1, kResourceParts3Flags, 1, RiskLevel::kNone, true},
    CommandSpec{"resource", "inspect", "Inspect a resource type and metadata", kResourceParts4Tools, 1, nullptr, 0, kResourceParts4Flags, 2, RiskLevel::kNone, false},
    CommandSpec{"resource", "get", "Read one resource property", kResourceParts5Tools, 1, nullptr, 0, kResourceParts5Flags, 3, RiskLevel::kNone, false},
    CommandSpec{"resource", "set", "Write one resource property", kResourceParts6Tools, 1, nullptr, 0, kResourceParts6Flags, 5, RiskLevel::kLow, false},
    CommandSpec{"resource", "save", "Save a resource to disk", kResourceParts7Tools, 1, nullptr, 0, kResourceParts7Flags, 4, RiskLevel::kLow, false},
    CommandSpec{"resource", "import", "Reimport one or more assets", kResourceParts8Tools, 1, nullptr, 0, kResourceParts8Flags, 2, RiskLevel::kLow, false},
    CommandSpec{"resource", "rename", "Rename a resource and rewrite references", kResourceParts9Tools, 1, nullptr, 0, kResourceParts9Flags, 3, RiskLevel::kHigh, false},
    CommandSpec{"resource", "move", "Move a resource and rewrite references", kResourceParts10Tools, 1, nullptr, 0, kResourceParts10Flags, 3, RiskLevel::kHigh, false},
    CommandSpec{"resource", "references", "Find references to a resource", kResourceParts11Tools, 1, nullptr, 0, kResourceParts11Flags, 3, RiskLevel::kNone, false},
};

inline constexpr std::size_t kResourceCommandCount = 12;

}  // namespace spec
}  // namespace cli
}  // namespace gda
