#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace gda {
namespace cli {
namespace spec {

enum class FlagType { kString, kNumber, kBoolean };
enum class FlagScope { kGlobal, kCommand };
enum class RiskLevel { kNone, kLow, kHigh };

struct FlagSpec {
  std::string_view name;
  FlagType type;
  FlagScope scope;
  std::string_view description;
  const std::string_view* conflicts;
  std::size_t conflicts_count;
};

struct PositionalSpec {
  std::string_view name;
  bool numeric;
  bool required;
  std::string_view description;
};

struct CommandSpec {
  std::string_view group;
  std::string_view subcommand;
  std::string_view description;
  const std::string_view* tools;
  std::size_t tool_count;
  const PositionalSpec* positional;
  std::size_t positional_count;
  const FlagSpec* flags;
  std::size_t flag_count;
  RiskLevel risk;
  bool long_running;
};

struct GroupSpec {
  std::string_view name;
  std::string_view description;
};

struct AliasSpec {
  std::string_view from;
  std::string_view to;
};

struct FlagMigrationSpec {
  std::string_view from;
  std::string_view to;
  std::string_view reason;
};

struct ExitCodeSpec {
  int code;
  std::string_view meaning;
};

struct CommandSpan {
  const CommandSpec* items;
  std::size_t count;
};

extern const GroupSpec kGroups[];
extern const std::size_t kGroupCount;
extern const AliasSpec kAliases[];
extern const std::size_t kAliasCount;
extern const FlagMigrationSpec kFlagMigrations[];
extern const std::size_t kFlagMigrationCount;
extern const ExitCodeSpec kExitCodes[];
extern const std::size_t kExitCodeCount;
extern const CommandSpan kCommandSources[];
extern const std::size_t kCommandSourceCount;
extern const CommandSpec* const kManifestOrder[];
extern const std::size_t kManifestOrderCount;

std::string command_path(const CommandSpec& spec);
std::string command_invoke(const CommandSpec& spec);
std::string command_action(const CommandSpec& spec);
std::string_view flag_type_name(FlagType type);
std::string_view risk_name(RiskLevel risk);

std::size_t command_count();
const CommandSpec& command_at(std::size_t index);
const CommandSpec* find_command(std::string_view path);
const CommandSpec* find_subcommand(std::string_view group, std::string_view subcommand);
const GroupSpec* find_group(std::string_view name);
std::size_t group_command_count(std::string_view group);
std::size_t manifest_command_count();
std::string manifest_json();

}  // namespace spec
}  // namespace cli
}  // namespace gda
