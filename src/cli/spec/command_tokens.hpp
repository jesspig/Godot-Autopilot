#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

struct CommandTokens {
  std::vector<std::string> tokens;
  std::vector<std::size_t> indexes;
};

CommandTokens extract_command_tokens(const std::vector<std::string>& argv);
const CommandSpec* resolve_command(const std::vector<std::string>& tokens);
const CommandSpec* find_alias(std::string_view text, std::size_t& consumed_words);
bool is_group_name(std::string_view name);
std::string_view default_subcommand(std::string_view group);
bool is_group_runner(std::string_view group);
bool is_legacy_command(std::string_view name);

}  // namespace spec
}  // namespace cli
}  // namespace gda
