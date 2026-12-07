#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

struct GlobalFlagView {
  std::string_view name;
  FlagType type = FlagType::kBoolean;
  std::string_view description;
  bool repeatable = false;
  const std::string_view* conflicts = nullptr;
  std::size_t conflicts_count = 0;
};

std::vector<GlobalFlagView> global_flags();
std::vector<GlobalFlagView> all_known_flags();
std::string flag_line(const GlobalFlagView& flag);

std::string root_help_text();
std::string group_help_text(std::string_view group, bool& found);
std::string leaf_help_text(const CommandSpec& spec);
std::string commands_help_text();
std::string help_text_for_tokens(const std::vector<std::string>& tokens, bool& found);
std::vector<std::string> completion_candidates(const std::vector<std::string>& argv);

}  // namespace spec
}  // namespace cli
}  // namespace gda
