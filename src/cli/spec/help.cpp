#include "spec/help.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include <version.hpp>

#include "spec/command_spec.hpp"
#include "spec/command_tables.hpp"
#include "spec/command_tokens.hpp"
#include "spec/global_flags.hpp"

namespace gda {
namespace cli {
namespace spec {
namespace {

constexpr std::string_view kGlobalOptionDescription = "Global option";

std::string pad_end(std::string_view text, std::size_t width) {
  std::string result(text);
  while (result.size() < width) result.push_back(' ');
  return result;
}

std::string value_suffix(FlagType type) {
  if (type == FlagType::kNumber) return " <n>";
  if (type == FlagType::kString) return " <text>";
  return std::string();
}

std::vector<std::string> top_level_names() {
  std::vector<std::string> names;
  for (std::size_t index = 0; index < kAliasCount; ++index) {
    const std::string_view from = kAliases[index].from;
    if (from.find(' ') != std::string_view::npos) continue;
    if (from == "diagnose") continue;
    names.push_back(std::string(from));
  }
  names.push_back("batch");
  std::sort(names.begin(), names.end());
  return names;
}

std::string top_level_description(std::string_view name) {
  if (name == "batch") return "Run multiple tool calls over one native IPC session";
  for (std::size_t index = 0; index < kAliasCount; ++index) {
    if (kAliases[index].from != name) continue;
    const CommandSpec* spec = find_command(kAliases[index].to);
    return spec == nullptr ? std::string() : std::string(spec->description);
  }
  return std::string();
}

std::string exit_code_block() {
  std::string text;
  for (std::size_t index = 0; index < kExitCodeCount; ++index) {
    text += "  " + std::to_string(kExitCodes[index].code) + "  " + std::string(kExitCodes[index].meaning) + "\n";
  }
  return text;
}

std::string usage_of(const CommandSpec& spec) {
  std::string usage;
  for (std::size_t index = 0; index < spec.positional_count; ++index) {
    const PositionalSpec& entry = spec.positional[index];
    if (!usage.empty()) usage.push_back(' ');
    usage += entry.required ? "<" : "[";
    usage += std::string(entry.name);
    usage += entry.required ? ">" : "]";
  }
  if (!usage.empty()) usage.push_back(' ');
  usage += "[flags]";
  return usage;
}

std::string invoke_path(const CommandSpec& spec) {
  std::string path = command_path(spec);
  const std::size_t dot = path.find('.');
  if (dot != std::string::npos) path[dot] = ' ';
  return path;
}

std::vector<std::string> group_leaves(std::string_view group) {
  std::vector<std::string> leaves;
  for (std::size_t index = 0; index < command_count(); ++index) {
    const CommandSpec& spec = command_at(index);
    if (spec.group == group) leaves.push_back(std::string(spec.subcommand));
  }
  return leaves;
}

std::vector<std::string> flag_names(const CommandSpec& spec) {
  std::vector<std::string> names;
  for (std::size_t index = 0; index < spec.flag_count; ++index) names.push_back(std::string(spec.flags[index].name));
  return names;
}

std::vector<std::string> global_flag_names() {
  std::vector<std::string> names;
  for (const GlobalFlagView& flag : global_flags()) names.push_back(std::string(flag.name));
  names.push_back("--help");
  return names;
}

std::vector<std::string> filter_prefix(const std::vector<std::string>& values, const std::string& prefix) {
  std::vector<std::string> filtered;
  for (const std::string& value : values) {
    if (value.rfind(prefix, 0) == 0) filtered.push_back(value);
  }
  std::sort(filtered.begin(), filtered.end());
  return filtered;
}

}  // namespace

std::vector<GlobalFlagView> global_flags() {
  std::vector<GlobalFlagView> flags;
  for (std::size_t index = 0; index < global_flag_count(); ++index) {
    GlobalFlagView view;
    view.name = global_flag_name_at(index);
    view.type = global_flag_type_at(index);
    view.description = view.name == "--json" ? "Alias for --format json" : kGlobalOptionDescription;
    view.repeatable = flag_is_repeatable(view.name);
    flags.push_back(view);
  }
  return flags;
}

std::vector<GlobalFlagView> all_known_flags() {
  std::vector<GlobalFlagView> flags = global_flags();
  for (std::size_t index = 0; index < command_count(); ++index) {
    const CommandSpec& spec = command_at(index);
    for (std::size_t flag = 0; flag < spec.flag_count; ++flag) {
      const FlagSpec& entry = spec.flags[flag];
      bool present = false;
      for (const GlobalFlagView& known : flags) {
        if (known.name == entry.name) {
          present = true;
          break;
        }
      }
      if (present) continue;
      GlobalFlagView view;
      view.name = entry.name;
      view.type = entry.type;
      view.description = entry.description;
      view.repeatable = flag_is_repeatable(entry.name);
      flags.push_back(view);
    }
  }
  if (flags.size() > 1) {
    std::sort(flags.begin(), flags.end(), [](const GlobalFlagView& left, const GlobalFlagView& right) {
      return left.name < right.name;
    });
  }
  return flags;
}

std::string flag_line(const GlobalFlagView& flag) {
  std::string line = "  ";
  line += std::string(flag.name);
  line += value_suffix(flag.type);
  line += "  ";
  line += std::string(flag.description);
  if (flag.repeatable) line += " (repeatable)";
  if (flag.conflicts != nullptr && flag.conflicts_count > 0) {
    line += " (conflicts: ";
    for (std::size_t index = 0; index < flag.conflicts_count; ++index) {
      if (index > 0) line += ", ";
      line += std::string(flag.conflicts[index]);
    }
    line += ")";
  }
  return line;
}

std::string root_help_text() {
  std::string text;
  text += "gda ";
  text += GDA_VERSION;
  text += " — Godot Autopilot CLI\n\nUsage:\n  gda [global options] <command> [args...]\n\nCommands:\n";
  for (const std::string& name : top_level_names()) {
    text += "  " + pad_end(name, 12) + " " + top_level_description(name) + "\n";
  }
  text += "\nGlobal options:\n";
  text += "  --format <json>  Machine output format; --json is the compatibility alias\n";
  for (const GlobalFlagView& flag : all_known_flags()) {
    if (flag.name == "--format") continue;
    text += flag_line(flag) + "\n";
  }
  text += "\nDomains:\n";
  for (std::size_t index = 0; index < kGroupCount; ++index) {
    text += "  " + pad_end(kGroups[index].name, 12) + " " + std::string(kGroups[index].description) + "\n";
  }
  text += "\nExit codes:\n" + exit_code_block();
  if (!text.empty() && text.back() == '\n') text.pop_back();
  return text;
}

std::string group_help_text(std::string_view group, bool& found) {
  found = false;
  std::string text;
  const GroupSpec* spec = find_group(group);
  if (spec == nullptr) return text;
  found = true;
  text += "gda " + std::string(spec->name) + " — " + std::string(spec->description) + "\n\nUsage:\n  gda " +
          std::string(spec->name) + " <subcommand> [args...]\n\nSubcommands:\n";
  for (std::size_t index = 0; index < command_count(); ++index) {
    const CommandSpec& command = command_at(index);
    if (command.group != group) continue;
    text += "  " + pad_end(command.subcommand, 12) + " " + std::string(command.description) + "\n";
  }
  text += "\nRun gda " + std::string(spec->name) + " <subcommand> --help for details.";
  return text;
}

std::string leaf_help_text(const CommandSpec& spec) {
  std::string text;
  text += "gda " + command_path(spec) + " — " + std::string(spec.description) + "\n\nUsage:\n  gda " +
          invoke_path(spec) + " " + usage_of(spec) + "\n\n";
  text += "Subcommand: " + std::string(spec.subcommand) + "\n";
  text += "Group: " + std::string(spec.group) + "\n";
  text += "Invoke: gda " + invoke_path(spec) + "\n";
  std::string tools;
  for (std::size_t index = 0; index < spec.tool_count; ++index) {
    if (index > 0) tools += ", ";
    tools += std::string(spec.tools[index]);
  }
  text += "Tools: " + (tools.empty() ? std::string("-") : tools) + "\n";
  text += "Action: " + command_action(spec) + "\n\n";
  if (spec.positional_count > 0) {
    text += "Arguments:\n";
    for (std::size_t index = 0; index < spec.positional_count; ++index) {
      const PositionalSpec& entry = spec.positional[index];
      text += "  <" + std::string(entry.name) + ">  " + std::string(entry.description);
      if (!entry.required) text += " (optional)";
      text += "\n";
    }
    text += "\n";
  }
  text += "Flags:\n";
  for (const GlobalFlagView& flag : global_flags()) text += flag_line(flag) + "\n";
  if (spec.flag_count > 0) {
    text += "\nFlags for " + command_path(spec) + ":\n";
    for (std::size_t index = 0; index < spec.flag_count; ++index) {
      GlobalFlagView view;
      view.name = spec.flags[index].name;
      view.type = spec.flags[index].type;
      view.description = spec.flags[index].description;
      view.repeatable = flag_is_repeatable(view.name);
      view.conflicts = spec.flags[index].conflicts;
      view.conflicts_count = spec.flags[index].conflicts_count;
      text += "  " + flag_line(view).substr(2) + "\n";
    }
  }
  text += "\nOutput: gda.result.v1 (envelope)\n";
  text += "Risk: " + std::string(risk_name(spec.risk)) + "\n";
  text += std::string("Long running: ") + (spec.long_running ? "yes" : "no") + "\n";
  text += "\nExit codes:\n" + exit_code_block();
  text += "\nExamples:\n  gda " + invoke_path(spec) + "  Example invocation";
  return text;
}

std::string commands_help_text() {
  std::string text;
  text += "gda commands — Inspect the declarative command manifest\n\nUsage:\n  gda commands --json\n\n";
  text +=
      "Outputs every command's name, path, positional arguments, flags, output schema, risk, and invoke target.\n";
  text += "The manifest is generated from the same CliCommandSpec used for help, completion, and tests.\n\nDomains:\n";
  for (std::size_t index = 0; index < kGroupCount; ++index) {
    text += "  " + pad_end(kGroups[index].name, 12) + " " + std::string(kGroups[index].description) + "\n";
  }
  std::string trimmed = text;
  if (!trimmed.empty() && trimmed.back() == '\n') trimmed.pop_back();
  return trimmed;
}

std::string help_text_for_tokens(const std::vector<std::string>& tokens, bool& found) {
  found = false;
  if (!tokens.empty() && tokens[0] == "commands") {
    found = true;
    return commands_help_text();
  }
  if (tokens.size() >= 2 && is_group_name(tokens[0])) {
    const CommandSpec* spec = find_command(tokens[0] + "." + tokens[1]);
    if (spec != nullptr) {
      found = true;
      return leaf_help_text(*spec);
    }
  }
  const CommandSpec* resolved = resolve_command(tokens);
  if (resolved != nullptr) {
    found = true;
    return leaf_help_text(*resolved);
  }
  if (tokens.size() == 1 && is_group_name(tokens[0])) {
    bool group_found = false;
    const std::string text = group_help_text(tokens[0], group_found);
    found = group_found;
    return text;
  }
  return std::string();
}

std::vector<std::string> completion_candidates(const std::vector<std::string>& argv) {
  const std::string current = argv.empty() ? std::string() : argv.back();
  const CommandTokens extracted = extract_command_tokens(argv);
  std::vector<std::string> tokens;
  for (const std::string& token : extracted.tokens) {
    if (!token.empty()) tokens.push_back(token);
  }
  const std::vector<std::string> flags = global_flag_names();
  std::vector<std::string> domains;
  for (std::size_t index = 0; index < kGroupCount; ++index) domains.push_back(std::string(kGroups[index].name));
  domains.push_back("commands");
  if (current.rfind("--", 0) == 0) {
    const CommandSpec* spec = resolve_command(tokens);
    std::vector<std::string> candidates = spec == nullptr ? flags : [&]() {
      std::vector<std::string> merged = flag_names(*spec);
      merged.insert(merged.end(), flags.begin(), flags.end());
      return merged;
    }();
    return filter_prefix(candidates, current);
  }
  if (tokens.empty()) return filter_prefix(domains, current);
  if (tokens.size() == 1) {
    if (is_group_name(tokens[0])) {
      const std::string prefix = tokens[0] == current ? std::string() : current;
      return filter_prefix(group_leaves(tokens[0]), prefix);
    }
    if (tokens[0] == current) return filter_prefix(domains, current);
    return filter_prefix(flags, current);
  }
  if (is_group_name(tokens[0])) return filter_prefix(group_leaves(tokens[0]), current);
  const CommandSpec* spec = resolve_command(tokens);
  if (spec == nullptr) return std::vector<std::string>();
  std::vector<std::string> candidates = flag_names(*spec);
  candidates.insert(candidates.end(), flags.begin(), flags.end());
  return filter_prefix(candidates, current);
}

}  // namespace spec
}  // namespace cli
}  // namespace gda
