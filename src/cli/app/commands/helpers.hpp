#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "app/commands/context.hpp"
#include "model/json_value.hpp"
#include "services/target/target.hpp"

namespace gda {
namespace cli {
namespace app {

target::TargetSelector selector_from(const spec::OptionsView& options);
int request_timeout_millis(const spec::OptionsView& options);
int auth_timeout_millis(const spec::OptionsView& options);
std::string native_identity(const target::ResolvedTarget& target);
bool is_protocol_tool(std::string_view name);
std::string tool_risk(std::string_view tool);
model::JsonValue string_array(const std::vector<std::string>& values);
std::vector<std::string> split_tags(std::string_view text);
std::string lower_text(std::string_view text);
model::JsonValue empty_object();
model::JsonValue null_value();
void for_each_jsonl_object(const std::string& file,
                           const std::function<void(const model::JsonValue&)>& visit);

}  // namespace app
}  // namespace cli
}  // namespace gda
