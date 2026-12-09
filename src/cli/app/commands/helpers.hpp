#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/commands/context.hpp"
#include "model/json_value.hpp"
#include "services/gcp/request.hpp"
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
double round_digits(double value, int digits);
double percentile_value(const std::vector<double>& sorted, double ratio);
bool matches_verb(const std::string& name, const std::vector<std::string>& verbs);
bool is_write_tool(const std::string& name);
bool is_read_tool(const std::string& name);
model::JsonValue top_entries(const std::map<std::string, double>& counts);
std::vector<services::gcp::RequestParam> encode_json_object_params(const model::JsonValue& args);
std::vector<std::string> list_jsonl_files(const std::string& directory);
void for_each_jsonl_object(const std::string& file,
                           const std::function<void(const model::JsonValue&)>& visit);

}  // namespace app
}  // namespace cli
}  // namespace gda
