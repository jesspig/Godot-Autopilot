#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

struct OptionValue {
  std::string name;
  FlagType type = FlagType::kString;
  bool boolean = false;
  double number = 0.0;
  std::string text;
  std::vector<std::string> texts;
};

struct ParseFailure {
  std::string message;
  std::string suggestion;

  bool failed() const { return !message.empty(); }
  void clear() {
    message.clear();
    suggestion.clear();
  }
};

class OptionsView {
 public:
  bool has(std::string_view name) const;
  bool boolean(std::string_view name) const;
  bool text(std::string_view name, std::string& out) const;
  bool number(std::string_view name, double& out) const;
  std::vector<std::string> texts(std::string_view name) const;

  bool option_has(std::string_view key) const;
  bool option_boolean(std::string_view key) const;
  bool option_text(std::string_view key, std::string& out) const;

  const std::vector<std::string>& positionals() const { return positionals_; }
  void remove_leading_positionals(std::size_t count) {
    if (count >= positionals_.size()) {
      positionals_.clear();
      return;
    }
    positionals_.erase(positionals_.begin(), positionals_.begin() + static_cast<std::ptrdiff_t>(count));
  }
  const std::vector<OptionValue>& values() const { return values_; }

  void clear();
  void add_flag(const OptionValue& value);
  void add_keyed(std::string_view key, const OptionValue& value);
  void add_positional(std::string value);
  OptionValue* find_mutable_flag(std::string_view name);
  OptionValue* find_mutable_key(std::string_view key);

 private:
  std::vector<OptionValue> values_;
  std::vector<OptionValue> keyed_;
  std::vector<std::string> positionals_;
};

bool parse_options(const CommandSpec& spec, const std::vector<std::string>& argv, OptionsView& out,
                   ParseFailure& failure);
bool parse_global_options(const std::vector<std::string>& argv, OptionsView& out, ParseFailure& failure);

}  // namespace spec
}  // namespace cli
}  // namespace gda
