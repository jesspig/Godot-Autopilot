#include "spec/global_flags.hpp"

#include "spec/command_spec.hpp"

#include "spec/command_tables.hpp"

#include <cstddef>
#include <string>

namespace gda {
namespace cli {
namespace spec {
namespace {

struct FlagTypeEntry {
  std::string_view name;
  FlagType type;
};

struct ValueAliasEntry {
  std::string_view name;
  std::string_view key;
  std::string_view value;
};

struct OptionKeyEntry {
  std::string_view name;
  std::string_view key;
};

constexpr FlagTypeEntry kGlobalFlagTypes[] = {
    {"--all-buckets", FlagType::kBoolean},
    {"--all-projects", FlagType::kBoolean},
    {"--args", FlagType::kString},
    {"--args-file", FlagType::kString},
    {"--artifact", FlagType::kString},
    {"--auth-timeout", FlagType::kString},
    {"--call-wait", FlagType::kBoolean},
    {"--category", FlagType::kString},
    {"--check", FlagType::kBoolean},
    {"--class", FlagType::kString},
    {"--confirm", FlagType::kBoolean},
    {"--docs-file", FlagType::kString},
    {"--engine", FlagType::kString},
    {"--export-format", FlagType::kString},
    {"--force-any", FlagType::kBoolean},
    {"--force-clear", FlagType::kBoolean},
    {"--force-install", FlagType::kBoolean},
    {"--force-stop", FlagType::kBoolean},
    {"--format", FlagType::kString},
    {"--full", FlagType::kBoolean},
    {"--godot", FlagType::kString},
    {"--headless", FlagType::kBoolean},
    {"--help", FlagType::kBoolean},
    {"--id", FlagType::kString},
    {"--include", FlagType::kString},
    {"--input-file", FlagType::kString},
    {"--interval", FlagType::kString},
    {"--json", FlagType::kBoolean},
    {"--kind", FlagType::kString},
    {"--limit", FlagType::kString},
    {"--member", FlagType::kString},
    {"--no-import", FlagType::kBoolean},
    {"--offline", FlagType::kBoolean},
    {"--path", FlagType::kString},
    {"--play", FlagType::kBoolean},
    {"--pretty", FlagType::kBoolean},
    {"--probe-level", FlagType::kString},
    {"--probe-port", FlagType::kString},
    {"--progress", FlagType::kBoolean},
    {"--project", FlagType::kString},
    {"--projects", FlagType::kBoolean},
    {"--protocol", FlagType::kString},
    {"--prune", FlagType::kBoolean},
    {"--raw", FlagType::kBoolean},
    {"--report-file", FlagType::kString},
    {"--save", FlagType::kString},
    {"--save-images", FlagType::kString},
    {"--section", FlagType::kString},
    {"--skill-file", FlagType::kString},
    {"--slow", FlagType::kString},
    {"--socket", FlagType::kString},
    {"--source", FlagType::kString},
    {"--stale", FlagType::kBoolean},
    {"--tag", FlagType::kString},
    {"--tags", FlagType::kString},
    {"--tail", FlagType::kString},
    {"--timeout", FlagType::kString},
    {"--version", FlagType::kBoolean},
    {"--wait", FlagType::kString},
    {"--with-csharp-runtime", FlagType::kBoolean},
};

constexpr std::string_view kRepeatableFlags[] = {
    "--include",
    "--tag",
};

constexpr std::string_view kRetiredFlags[] = {
    "--port",
};

constexpr ValueAliasEntry kValueAliases[] = {
    {"--json", "formatText", "json"},
};

constexpr OptionKeyEntry kOptionKeys[] = {
    {"--id", "id"},
    {"--project", "project"},
    {"--timeout", "timeoutText"},
    {"--auth-timeout", "authTimeoutText"},
    {"--category", "category"},
    {"--tags", "tagsText"},
    {"--tag", "tag"},
    {"--include", "include"},
    {"--artifact", "artifactText"},
    {"--path", "pathText"},
    {"--source", "sourceText"},
    {"--args", "argsJson"},
    {"--args-file", "argsFile"},
    {"--save-images", "saveImages"},
    {"--godot", "godot"},
    {"--wait", "waitText"},
    {"--tail", "tailText"},
    {"--probe-level", "probe"},
    {"--probe-port", "probe"},
    {"--report-file", "file"},
    {"--skill-file", "file"},
    {"--input-file", "file"},
    {"--socket", "socketText"},
    {"--format", "formatText"},
    {"--export-format", "exportFormat"},
    {"--slow", "slowText"},
    {"--limit", "limitText"},
    {"--save", "saveText"},
    {"--interval", "intervalText"},
    {"--docs-file", "docsFile"},
    {"--section", "section"},
    {"--member", "member"},
    {"--kind", "kind"},
    {"--engine", "engine"},
    {"--class", "classFilter"},
    {"--pretty", "pretty"},
    {"--raw", "raw"},
    {"--help", "help"},
    {"--version", "version"},
    {"--headless", "headless"},
    {"--play", "play"},
    {"--no-import", "noImport"},
    {"--force-stop", "force"},
    {"--force-any", "forceAny"},
    {"--force-clear", "force"},
    {"--force-install", "force"},
    {"--all-projects", "all"},
    {"--all-buckets", "all"},
    {"--projects", "projectsView"},
    {"--stale", "stale"},
    {"--progress", "progress"},
    {"--offline", "offline"},
    {"--with-csharp-runtime", "withCsharpRuntime"},
    {"--check", "check"},
    {"--confirm", "confirm"},
    {"--call-wait", "callWait"},
    {"--full", "full"},
    {"--prune", "prune"},
};

constexpr std::string_view kRetiredPortFlag = "--port";
constexpr std::string_view kRetiredPortMessage = "--port 不再支持；请使用 --id 或 --project";

template <typename Entry, std::size_t Count, typename Predicate>
const Entry* find_entry(const Entry (&entries)[Count], Predicate predicate) {
  for (std::size_t index = 0; index < Count; ++index) {
    if (predicate(entries[index])) return &entries[index];
  }
  return nullptr;
}

}  // namespace

bool global_flag_type(std::string_view name, FlagType& type) {
  const FlagTypeEntry* entry = find_entry(kGlobalFlagTypes, [name](const FlagTypeEntry& item) {
    return item.name == name;
  });
  if (entry == nullptr) return false;
  type = entry->type;
  return true;
}

std::size_t global_flag_count() { return std::size(kGlobalFlagTypes); }

std::string_view global_flag_name_at(std::size_t index) {
  if (index >= std::size(kGlobalFlagTypes)) return std::string_view();
  return kGlobalFlagTypes[index].name;
}

FlagType global_flag_type_at(std::size_t index) { return kGlobalFlagTypes[index].type; }

bool flag_is_repeatable(std::string_view name) {
  for (const std::string_view entry : kRepeatableFlags) {
    if (entry == name) return true;
  }
  return false;
}

bool flag_is_retired(std::string_view name) {
  for (const std::string_view entry : kRetiredFlags) {
    if (entry == name) return true;
  }
  return false;
}

std::string flag_migration_message(std::string_view name) {
  if (name == kRetiredPortFlag) return std::string(kRetiredPortMessage);
  for (std::size_t index = 0; index < kFlagMigrationCount; ++index) {
    const FlagMigrationSpec& migration = kFlagMigrations[index];
    if (migration.from != name) continue;
    std::string message(name);
    message += " has been renamed to ";
    message.append(migration.to);
    message += "; use ";
    message.append(migration.to);
    message += " instead.";
    return message;
  }
  return std::string();
}

std::string_view value_alias_key(std::string_view name) {
  const ValueAliasEntry* entry = find_entry(kValueAliases, [name](const ValueAliasEntry& item) {
    return item.name == name;
  });
  if (entry == nullptr) return std::string_view();
  return entry->key;
}

std::string_view value_alias_value(std::string_view name) {
  const ValueAliasEntry* entry = find_entry(kValueAliases, [name](const ValueAliasEntry& item) {
    return item.name == name;
  });
  if (entry == nullptr) return std::string_view();
  return entry->value;
}

std::string_view flag_option_key(std::string_view name) {
  const OptionKeyEntry* entry = find_entry(kOptionKeys, [name](const OptionKeyEntry& item) {
    return item.name == name;
  });
  if (entry == nullptr) return std::string_view();
  return entry->key;
}

}  // namespace spec
}  // namespace cli
}  // namespace gda
