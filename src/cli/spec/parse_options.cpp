#include "spec/parse_options.hpp"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <string>

#include "spec/global_flags.hpp"

namespace gda {
namespace cli {
namespace spec {
namespace {

constexpr std::string_view kGlobalFallbackPath = "gda.options";

struct ParseRules {
  const CommandSpec* command = nullptr;
  std::string_view path;
  bool unlimited_positionals = false;
};

const FlagSpec* command_flag(const CommandSpec* command, std::string_view name) {
  if (command == nullptr) return nullptr;
  for (std::size_t index = 0; index < command->flag_count; ++index) {
    if (command->flags[index].name == name) return &command->flags[index];
  }
  return nullptr;
}

bool any_command_flag_type(std::string_view name, FlagType& type) {
  for (std::size_t index = 0; index < command_count(); ++index) {
    const FlagSpec* flag = command_flag(&command_at(index), name);
    if (flag != nullptr) {
      type = flag->type;
      return true;
    }
  }
  return false;
}

bool allowed_flag_type(const ParseRules& rules, std::string_view name, FlagType& type) {
  if (global_flag_type(name, type)) return true;
  const FlagSpec* flag = command_flag(rules.command, name);
  if (flag != nullptr) {
    type = flag->type;
    return true;
  }
  return rules.command == nullptr && any_command_flag_type(name, type);
}

bool check_conflicts(const FlagSpec* flag, std::string_view name, const OptionsView& out,
                     ParseFailure& failure, const ParseRules& rules);

void fail(ParseFailure& failure, const ParseRules& rules, const std::string& detail) {
  failure.message = "gda " + std::string(rules.path) + ": " + detail;
  failure.suggestion = "Run gda " + std::string(rules.path) + " --help for valid arguments.";
}

bool is_space(char ch) {
  return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f';
}

std::string trim(std::string_view text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end && is_space(text[begin])) ++begin;
  while (end > begin && is_space(text[end - 1])) --end;
  return std::string(text.substr(begin, end - begin));
}

bool parse_number(std::string_view text, double& out) {
  const std::string trimmed = trim(text);
  if (trimmed.empty()) {
    out = 0.0;
    return true;
  }
  errno = 0;
  char* end = nullptr;
  const double value = std::strtod(trimmed.c_str(), &end);
  if (end == nullptr || *end != '\0') return false;
  if (!std::isfinite(value)) return false;
  out = value;
  return true;
}

bool check_conflicts(const FlagSpec* flag, std::string_view name, const OptionsView& out,
                     ParseFailure& failure, const ParseRules& rules) {
  if (flag == nullptr || flag->conflicts == nullptr) return true;
  for (std::size_t index = 0; index < flag->conflicts_count; ++index) {
    const std::string other(flag->conflicts[index]);
    if (out.has(other)) {
      fail(failure, rules, "option " + std::string(name) + " conflicts with " + other);
      return false;
    }
  }
  return true;
}

bool parse_into(const ParseRules& rules, const std::vector<std::string>& argv, OptionsView& out,
                ParseFailure& failure) {
  out.clear();
  failure.clear();
  std::vector<std::string> seen;
  bool only_positionals = false;
  for (std::size_t index = 0; index < argv.size(); ++index) {
    const std::string& token = argv[index];
    if (only_positionals) {
      out.add_positional(token);
      continue;
    }
    if (token == "--") {
      only_positionals = true;
      continue;
    }
    if (token.empty() || token[0] != '-') {
      out.add_positional(token);
      continue;
    }
    const std::size_t equals = token.find('=');
    const std::string name = equals == std::string::npos ? token : token.substr(0, equals);
    if (flag_is_retired(name)) {
      fail(failure, rules, flag_migration_message(name));
      return false;
    }
    const std::string_view alias_key = value_alias_key(name);
    const bool is_alias = !alias_key.empty();
    FlagType type = FlagType::kString;
    if (!is_alias && !allowed_flag_type(rules, name, type)) {
      const std::string migration = flag_migration_message(name);
      fail(failure, rules, migration.empty() ? "unknown option " + name : migration);
      return false;
    }
    const bool repeatable = flag_is_repeatable(name);
    bool already_seen = false;
    for (const std::string& entry : seen) {
      if (entry == name) {
        already_seen = true;
        break;
      }
    }
    if (!repeatable && already_seen) {
      fail(failure, rules, "option " + name + " specified more than once");
      return false;
    }
    seen.push_back(name);
    const FlagSpec* flag = command_flag(rules.command, name);
    if (is_alias) {
      if (equals != std::string::npos) {
        fail(failure, rules, "option " + name + " does not take a value");
        return false;
      }
      OptionValue value;
      value.name = name;
      value.type = FlagType::kString;
      value.text = std::string(value_alias_value(name));
      out.add_keyed(alias_key, value);
      continue;
    }
    if (type == FlagType::kBoolean) {
      if (equals != std::string::npos) {
        fail(failure, rules, "boolean option " + name + " does not take a value");
        return false;
      }
      OptionValue value;
      value.name = name;
      value.type = FlagType::kBoolean;
      value.boolean = true;
      out.add_flag(value);
      const std::string_view key = flag_option_key(name);
      if (!key.empty()) out.add_keyed(key, value);
      if (!check_conflicts(flag, name, out, failure, rules)) return false;
      continue;
    }
    std::string text;
    if (equals != std::string::npos) {
      text = token.substr(equals + 1);
    } else {
      if (index + 1 >= argv.size()) {
        fail(failure, rules, "option " + name + " requires a value");
        return false;
      }
      const std::string& next = argv[index + 1];
      if (!next.empty() && next[0] == '-' && next != "-") {
        fail(failure, rules, "option " + name + " requires a value");
        return false;
      }
      text = next;
      ++index;
    }
    OptionValue value;
    value.name = name;
    value.type = type;
    if (repeatable) {
      value.texts.push_back(text);
      OptionValue* existing = out.find_mutable_flag(name);
      if (existing != nullptr) {
        existing->texts.push_back(text);
        value = *existing;
      } else {
        out.add_flag(value);
      }
    } else if (type == FlagType::kNumber) {
      double number = 0.0;
      if (!parse_number(text, number)) {
        fail(failure, rules, "option " + name + " requires a number, got: " + text);
        return false;
      }
      value.number = number;
      out.add_flag(value);
    } else {
      value.text = text;
      out.add_flag(value);
    }
    const std::string_view key = flag_option_key(name);
    if (!key.empty()) {
      OptionValue keyed_value = value;
      keyed_value.name = name;
      out.add_keyed(key, keyed_value);
    }
    if (!check_conflicts(flag, name, out, failure, rules)) return false;
  }
  if (rules.unlimited_positionals) return true;
  std::size_t maximum = 0;
  for (std::size_t index = 0; index < rules.command->positional_count; ++index) ++maximum;
  if (out.positionals().size() > maximum) {
    fail(failure, rules,
         "too many positional arguments (expected at most " + std::to_string(maximum) + ", got " +
             std::to_string(out.positionals().size()) + ")");
    return false;
  }
  for (std::size_t index = 0; index < rules.command->positional_count; ++index) {
    const PositionalSpec& entry = rules.command->positional[index];
    if (entry.required && index >= out.positionals().size()) {
      fail(failure, rules, "missing required argument <" + std::string(entry.name) + ">");
      return false;
    }
  }
  return true;
}

}  // namespace

bool OptionsView::has(std::string_view name) const {
  for (const OptionValue& value : values_) {
    if (value.name == name) return true;
  }
  return false;
}

bool OptionsView::boolean(std::string_view name) const {
  for (const OptionValue& value : values_) {
    if (value.name == name) return value.boolean;
  }
  for (const OptionValue& value : keyed_) {
    if (value.name == name) return value.boolean;
  }
  return false;
}

bool OptionsView::text(std::string_view name, std::string& out) const {
  for (const OptionValue& value : values_) {
    if (value.name != name) continue;
    if (!value.texts.empty()) {
      out = value.texts.back();
      return true;
    }
    out = value.text;
    return true;
  }
  for (const OptionValue& value : keyed_) {
    if (value.name != name) continue;
    if (!value.texts.empty()) {
      out = value.texts.back();
      return true;
    }
    out = value.text;
    return true;
  }
  return false;
}

bool OptionsView::number(std::string_view name, double& out) const {
  for (const OptionValue& value : values_) {
    if (value.name != name) continue;
    out = value.number;
    return true;
  }
  for (const OptionValue& value : keyed_) {
    if (value.name != name) continue;
    out = value.number;
    return true;
  }
  return false;
}

std::vector<std::string> OptionsView::texts(std::string_view name) const {
  for (const OptionValue& value : values_) {
    if (value.name == name) return value.texts;
  }
  for (const OptionValue& value : keyed_) {
    if (value.name == name) return value.texts;
  }
  return std::vector<std::string>();
}

bool OptionsView::option_has(std::string_view key) const {
  for (const OptionValue& value : keyed_) {
    if (value.name == key) return true;
  }
  return false;
}

bool OptionsView::option_boolean(std::string_view key) const {
  for (const OptionValue& value : keyed_) {
    if (value.name == key) return value.boolean;
  }
  return false;
}

bool OptionsView::option_text(std::string_view key, std::string& out) const {
  for (const OptionValue& value : keyed_) {
    if (value.name != key) continue;
    if (!value.texts.empty()) {
      out = value.texts.back();
      return true;
    }
    out = value.text;
    return true;
  }
  return false;
}

void OptionsView::clear() {
  values_.clear();
  keyed_.clear();
  positionals_.clear();
}

void OptionsView::add_flag(const OptionValue& value) { values_.push_back(value); }

void OptionsView::add_keyed(std::string_view key, const OptionValue& value) {
  for (OptionValue& existing : keyed_) {
    if (existing.name != key) continue;
    existing = value;
    existing.name = std::string(key);
    return;
  }
  OptionValue stored = value;
  stored.name = std::string(key);
  keyed_.push_back(stored);
}

void OptionsView::add_positional(std::string value) { positionals_.push_back(std::move(value)); }

OptionValue* OptionsView::find_mutable_flag(std::string_view name) {
  for (OptionValue& value : values_) {
    if (value.name == name) return &value;
  }
  return nullptr;
}

OptionValue* OptionsView::find_mutable_key(std::string_view key) {
  for (OptionValue& value : keyed_) {
    if (value.name == key) return &value;
  }
  return nullptr;
}

bool parse_options(const CommandSpec& spec, const std::vector<std::string>& argv, OptionsView& out,
                   ParseFailure& failure) {
  const std::string path = command_path(spec);
  const ParseRules rules{&spec, path, false};
  return parse_into(rules, argv, out, failure);
}

bool parse_global_options(const std::vector<std::string>& argv, OptionsView& out, ParseFailure& failure) {
  const ParseRules rules{nullptr, kGlobalFallbackPath, true};
  return parse_into(rules, argv, out, failure);
}

}  // namespace spec
}  // namespace cli
}  // namespace gda
