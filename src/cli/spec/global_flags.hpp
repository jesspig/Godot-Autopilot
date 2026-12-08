#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "spec/command_spec.hpp"

namespace gda {
namespace cli {
namespace spec {

bool global_flag_type(std::string_view name, FlagType& type);
std::size_t global_flag_count();
std::string_view global_flag_name_at(std::size_t index);
FlagType global_flag_type_at(std::size_t index);
bool flag_is_repeatable(std::string_view name);
bool flag_is_retired(std::string_view name);
std::string flag_migration_message(std::string_view name);
std::string_view value_alias_key(std::string_view name);
std::string_view value_alias_value(std::string_view name);
std::string_view flag_option_key(std::string_view name);

}  // namespace spec
}  // namespace cli
}  // namespace gda
