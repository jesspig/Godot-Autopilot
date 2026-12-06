#include "spec/command_spec.hpp"

#include <cstddef>
#include <string>
#include <string_view>

#include "model/json_text.hpp"
#include "spec/command_tables.hpp"

namespace gda {
namespace cli {
namespace spec {
namespace {

constexpr std::size_t total_command_count() {
  std::size_t total = 0;
  for (std::size_t source = 0; source < kCommandSourceCount; ++source) total += kCommandSources[source].count;
  return total;
}

constexpr const CommandSpec& flat_command(std::size_t index) {
  std::size_t cursor = index;
  for (std::size_t source = 0; source < kCommandSourceCount; ++source) {
    if (cursor < kCommandSources[source].count) return kCommandSources[source].items[cursor];
    cursor -= kCommandSources[source].count;
  }
  return kCommandSources[0].items[0];
}

constexpr bool has_command(std::string_view group, std::string_view subcommand) {
  for (std::size_t index = 0; index < total_command_count(); ++index) {
    const CommandSpec& spec = flat_command(index);
    if (spec.group == group && spec.subcommand == subcommand) return true;
  }
  return false;
}

constexpr bool has_path(std::string_view path) {
  const std::size_t dot = path.find('.');
  if (dot == std::string_view::npos) return false;
  return has_command(path.substr(0, dot), path.substr(dot + 1));
}

constexpr bool unique_command_identity() {
  for (std::size_t left = 0; left < total_command_count(); ++left) {
    for (std::size_t right = left + 1; right < total_command_count(); ++right) {
      const CommandSpec& first = flat_command(left);
      const CommandSpec& second = flat_command(right);
      if (first.group == second.group && first.subcommand == second.subcommand) return false;
    }
  }
  return true;
}

constexpr bool flags_are_unique() {
  for (std::size_t index = 0; index < total_command_count(); ++index) {
    const CommandSpec& spec = flat_command(index);
    for (std::size_t left = 0; left < spec.flag_count; ++left) {
      if (spec.flags[left].name.empty()) return false;
      for (std::size_t right = left + 1; right < spec.flag_count; ++right) {
        if (spec.flags[left].name == spec.flags[right].name) return false;
      }
    }
  }
  return true;
}

constexpr bool conflicts_are_declared() {
  for (std::size_t index = 0; index < total_command_count(); ++index) {
    const CommandSpec& spec = flat_command(index);
    for (std::size_t flag = 0; flag < spec.flag_count; ++flag) {
      const FlagSpec& entry = spec.flags[flag];
      for (std::size_t conflict = 0; conflict < entry.conflicts_count; ++conflict) {
        bool matched = false;
        for (std::size_t candidate = 0; candidate < spec.flag_count; ++candidate) {
          if (spec.flags[candidate].name == entry.conflicts[conflict]) matched = true;
        }
        if (!matched) return false;
      }
    }
  }
  return true;
}

constexpr bool alias_targets_exist() {
  for (std::size_t index = 0; index < kAliasCount; ++index) {
    if (!has_path(kAliases[index].to)) return false;
    if (kAliases[index].from.empty()) return false;
  }
  return true;
}

constexpr bool groups_exist() {
  for (std::size_t index = 0; index < total_command_count(); ++index) {
    const CommandSpec& spec = flat_command(index);
    bool matched = false;
    for (std::size_t group = 0; group < kGroupCount; ++group) {
      if (kGroups[group].name == spec.group) matched = true;
    }
    if (!matched) return false;
  }
  return true;
}

constexpr bool exit_codes_cover_six_states() {
  if (kExitCodeCount != 6) return false;
  constexpr int expected[6] = {0, 1, 2, 3, 4, 130};
  for (std::size_t index = 0; index < 6; ++index) {
    bool matched = false;
    for (std::size_t entry = 0; entry < kExitCodeCount; ++entry) {
      if (kExitCodes[entry].code == expected[index]) matched = true;
    }
    if (!matched) return false;
  }
  return true;
}

constexpr bool manifest_order_covers_every_command() {
  if (kManifestOrderCount != total_command_count()) return false;
  for (std::size_t index = 0; index < total_command_count(); ++index) {
    const CommandSpec* target = &flat_command(index);
    std::size_t seen = 0;
    for (std::size_t slot = 0; slot < kManifestOrderCount; ++slot) {
      if (kManifestOrder[slot] == target) ++seen;
    }
    if (seen != 1) return false;
  }
  return true;
}

static_assert(unique_command_identity(), "duplicate command path in the command table");
static_assert(flags_are_unique(), "duplicate or empty flag name inside a command");
static_assert(conflicts_are_declared(), "flag conflictsWith points at an undeclared flag");
static_assert(alias_targets_exist(), "alias target is not a declared command path");
static_assert(groups_exist(), "command references an undeclared group");
static_assert(exit_codes_cover_six_states(), "exit code table must cover exactly the six states");
static_assert(manifest_order_covers_every_command(), "manifest order must list each command exactly once");
static_assert(total_command_count() == 112, "frozen command surface: 112 commands");
static_assert(kGroupCount == 20, "frozen command surface: 20 groups");

void append_string_array(std::string& out, const std::string_view* items, std::size_t count) {
  out += '[';
  for (std::size_t index = 0; index < count; ++index) {
    if (index > 0) out += ',';
    json::append_string(out, items[index]);
  }
  out += ']';
}

void append_positional(std::string& out, const CommandSpec& spec) {
  out += '[';
  for (std::size_t index = 0; index < spec.positional_count; ++index) {
    if (index > 0) out += ',';
    const PositionalSpec& entry = spec.positional[index];
    out += "{\"name\":";
    json::append_string(out, entry.name);
    out += ",\"type\":";
    json::append_string(out, entry.numeric ? std::string_view("number") : std::string_view("string"));
    out += ",\"required\":";
    json::append_bool(out, entry.required);
    out += ",\"description\":";
    json::append_string(out, entry.description);
    out += '}';
  }
  out += ']';
}

void append_flags(std::string& out, const CommandSpec& spec) {
  out += '[';
  for (std::size_t index = 0; index < spec.flag_count; ++index) {
    if (index > 0) out += ',';
    const FlagSpec& entry = spec.flags[index];
    out += "{\"name\":";
    json::append_string(out, entry.name);
    out += ",\"type\":";
    json::append_string(out, flag_type_name(entry.type));
    out += ",\"scope\":";
    json::append_string(out, entry.scope == FlagScope::kGlobal ? std::string_view("global") : std::string_view("command"));
    out += ",\"description\":";
    json::append_string(out, entry.description);
    if (entry.conflicts_count > 0) {
      out += ",\"conflictsWith\":";
      append_string_array(out, entry.conflicts, entry.conflicts_count);
    }
    out += '}';
  }
  out += ']';
}

void append_command(std::string& out, const CommandSpec& spec) {
  out += "{\"name\":";
  json::append_string(out, spec.subcommand);
  out += ",\"path\":";
  json::append_string(out, command_path(spec));
  out += ",\"group\":";
  json::append_string(out, spec.group);
  out += ",\"subcommand\":";
  json::append_string(out, spec.subcommand);
  out += ",\"description\":";
  json::append_string(out, spec.description);
  out += ",\"tools\":";
  append_string_array(out, spec.tools, spec.tool_count);
  out += ",\"action\":";
  json::append_string(out, command_action(spec));
  out += ",\"positional\":";
  append_positional(out, spec);
  out += ",\"flags\":";
  append_flags(out, spec);
  out += ",\"output\":{\"schema\":\"gda.result.v1\",\"envelope\":true,\"description\":\"CLI envelope v1\"}";
  out += ",\"risk\":";
  json::append_string(out, risk_name(spec.risk));
  out += ",\"long_running\":";
  json::append_bool(out, spec.long_running);
  out += ",\"examples\":[{\"argv\":";
  json::append_string(out, command_invoke(spec));
  out += ",\"description\":\"Example invocation\"}]";
  out += ",\"invoke\":";
  json::append_string(out, command_invoke(spec));
  out += '}';
}

}  // namespace

std::string command_path(const CommandSpec& spec) {
  std::string path;
  path.reserve(spec.group.size() + spec.subcommand.size() + 1);
  path.append(spec.group);
  path += '.';
  path.append(spec.subcommand);
  return path;
}

std::string command_invoke(const CommandSpec& spec) {
  std::string invoke("gda ");
  invoke.append(spec.group);
  invoke += ' ';
  invoke.append(spec.subcommand);
  return invoke;
}

std::string command_action(const CommandSpec& spec) { return std::string("gcp.") + command_path(spec); }

std::string_view flag_type_name(FlagType type) {
  switch (type) {
    case FlagType::kString:
      return "string";
    case FlagType::kNumber:
      return "number";
    case FlagType::kBoolean:
      return "boolean";
  }
  return "string";
}

std::string_view risk_name(RiskLevel risk) {
  switch (risk) {
    case RiskLevel::kNone:
      return "none";
    case RiskLevel::kLow:
      return "low";
    case RiskLevel::kHigh:
      return "high";
  }
  return "none";
}

std::size_t command_count() { return total_command_count(); }

const CommandSpec& command_at(std::size_t index) { return flat_command(index); }

std::size_t manifest_command_count() { return kManifestOrderCount; }

const CommandSpec* find_subcommand(std::string_view group, std::string_view subcommand) {
  for (std::size_t index = 0; index < total_command_count(); ++index) {
    const CommandSpec& spec = flat_command(index);
    if (spec.group == group && spec.subcommand == subcommand) return &spec;
  }
  return nullptr;
}

const CommandSpec* find_command(std::string_view path) {
  const std::size_t dot = path.find('.');
  if (dot == std::string_view::npos) return nullptr;
  return find_subcommand(path.substr(0, dot), path.substr(dot + 1));
}

const GroupSpec* find_group(std::string_view name) {
  for (std::size_t index = 0; index < kGroupCount; ++index) {
    if (kGroups[index].name == name) return &kGroups[index];
  }
  return nullptr;
}

std::size_t group_command_count(std::string_view group) {
  std::size_t count = 0;
  for (std::size_t index = 0; index < total_command_count(); ++index) {
    if (flat_command(index).group == group) ++count;
  }
  return count;
}

std::string manifest_json() {
  std::string out;
  out.reserve(64 * 1024);
  out += "{\"schema_version\":1,\"generated_by\":";
  json::append_string(out, "cli/src/command-spec.ts");
  out += ",\"group_count\":";
  json::append_int(out, static_cast<long long>(kGroupCount));
  out += ",\"command_count\":";
  json::append_int(out, static_cast<long long>(total_command_count()));
  out += ",\"groups\":[";
  for (std::size_t index = 0; index < kGroupCount; ++index) {
    if (index > 0) out += ',';
    out += "{\"name\":";
    json::append_string(out, kGroups[index].name);
    out += ",\"description\":";
    json::append_string(out, kGroups[index].description);
    out += '}';
  }
  out += "],\"commands\":[";
  for (std::size_t index = 0; index < kManifestOrderCount; ++index) {
    if (index > 0) out += ',';
    append_command(out, *kManifestOrder[index]);
  }
  out += "],\"aliases\":[";
  for (std::size_t index = 0; index < kAliasCount; ++index) {
    if (index > 0) out += ',';
    out += "{\"from\":";
    json::append_string(out, kAliases[index].from);
    out += ",\"to\":";
    json::append_string(out, kAliases[index].to);
    out += '}';
  }
  out += "],\"flag_migrations\":[";
  for (std::size_t index = 0; index < kFlagMigrationCount; ++index) {
    if (index > 0) out += ',';
    out += "{\"from\":";
    json::append_string(out, kFlagMigrations[index].from);
    out += ",\"to\":";
    json::append_string(out, kFlagMigrations[index].to);
    out += ",\"reason\":";
    json::append_string(out, kFlagMigrations[index].reason);
    out += '}';
  }
  out += "],\"exit_codes\":[";
  for (std::size_t index = 0; index < kExitCodeCount; ++index) {
    if (index > 0) out += ',';
    out += "{\"code\":";
    json::append_int(out, kExitCodes[index].code);
    out += ",\"meaning\":";
    json::append_string(out, kExitCodes[index].meaning);
    out += '}';
  }
  out += "]}";
  return out;
}

}  // namespace spec
}  // namespace cli
}  // namespace gda
