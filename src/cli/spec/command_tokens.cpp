#include "spec/command_tokens.hpp"

#include "spec/command_tables.hpp"
#include "spec/global_flags.hpp"

#include <string>

namespace gda {
namespace cli {
namespace spec {
namespace {

struct DefaultSubcommand {
  std::string_view group;
  std::string_view subcommand;
};

constexpr DefaultSubcommand kDefaultSubcommands[] = {
    {"editor", "status"},  {"project", "list"},  {"tool", "list"},   {"doctor", "run"},
    {"diagnose", "diagnose"}, {"shell", "run"},  {"scene", "tree"},  {"script", "list"},
    {"resource", "list"},  {"game", "status"},  {"debug", "status"}, {"logs", "editor"},
    {"test", "list"},      {"job", "list"},     {"trace", "list"},  {"monitor", "status"},
};

constexpr std::string_view kGroupRunners[] = {
    "editor", "project", "tool",   "doctor", "diagnose", "shell",  "scene", "script",
    "resource", "game",  "debug",  "logs",   "test",     "job",    "trace", "monitor",
};

constexpr std::string_view kLegacyCommands[] = {
    "ping",    "status", "categories", "search",  "describe", "call",   "batch",
    "list",    "start",  "stop",       "restart", "logs",     "skills", "tools",
    "projects", "cache", "docs",       "install", "update",   "trace",  "monitor",
};

template <std::size_t Count>
bool contains(const std::string_view (&items)[Count], std::string_view value) {
  for (std::size_t index = 0; index < Count; ++index) {
    if (items[index] == value) return true;
  }
  return false;
}

}  // namespace

CommandTokens extract_command_tokens(const std::vector<std::string>& argv) {
  CommandTokens result;
  std::size_t index = 0;
  while (index < argv.size()) {
    const std::string& token = argv[index];
    if (token == "--") break;
    if (!token.empty() && token[0] == '-') {
      const std::size_t equals = token.find('=');
      const std::string name = equals == std::string::npos ? token : token.substr(0, equals);
      FlagType type = FlagType::kBoolean;
      const bool takes_value = equals == std::string::npos && global_flag_type(name, type) &&
                               type == FlagType::kString;
      index += takes_value ? 2 : 1;
      continue;
    }
    result.tokens.push_back(token);
    result.indexes.push_back(index);
    if (result.tokens.size() >= 2) break;
    ++index;
  }
  return result;
}

bool is_group_name(std::string_view name) {
  for (std::size_t index = 0; index < kGroupCount; ++index) {
    if (kGroups[index].name == name) return true;
  }
  return false;
}

const CommandSpec* find_alias(std::string_view text, std::size_t& consumed_words) {
  consumed_words = 0;
  for (std::size_t index = 0; index < kAliasCount; ++index) {
    if (kAliases[index].from != text) continue;
    const CommandSpec* command = find_command(kAliases[index].to);
    if (command == nullptr) return nullptr;
    consumed_words = 1;
    for (const char ch : text) {
      if (ch == ' ') ++consumed_words;
    }
    return command;
  }
  return nullptr;
}

const CommandSpec* resolve_command(const std::vector<std::string>& tokens) {
  if (tokens.empty()) return nullptr;
  if (tokens.size() >= 2 && is_group_name(tokens[0])) {
    const std::string direct = tokens[0] + "." + tokens[1];
    const CommandSpec* spec = find_command(direct);
    if (spec != nullptr) return spec;
  }
  for (std::size_t count : {static_cast<std::size_t>(2), static_cast<std::size_t>(1)}) {
    if (tokens.size() < count) continue;
    std::string alias;
    for (std::size_t index = 0; index < count; ++index) {
      if (index > 0) alias += " ";
      alias += tokens[index];
    }
    for (std::size_t index = 0; index < kAliasCount; ++index) {
      if (kAliases[index].from == alias) return find_command(kAliases[index].to);
    }
  }
  return nullptr;
}

std::string_view default_subcommand(std::string_view group) {
  for (const DefaultSubcommand& entry : kDefaultSubcommands) {
    if (entry.group == group) return entry.subcommand;
  }
  return std::string_view();
}

bool is_group_runner(std::string_view group) { return contains(kGroupRunners, group); }

bool is_legacy_command(std::string_view name) { return contains(kLegacyCommands, name); }

}  // namespace spec
}  // namespace cli
}  // namespace gda
