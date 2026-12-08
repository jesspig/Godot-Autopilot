#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "services/gcp/request.hpp"
#include "spec/parse_options.hpp"

namespace gda {
namespace cli {
namespace app {

struct DomainParam {
  enum class Source { kPositional, kFlag, kConstant, kMergeArgs, kSpreadFlag, kAppendArray };
  enum class Value { kText, kBoolean, kBooleanFalse, kNumber, kSeconds, kJson, kNumberDefault };
  Source source = Source::kFlag;
  int positional = 0;
  const char* flag = nullptr;
  const char* key = nullptr;
  Value value = Value::kText;
  const char* constant = nullptr;
};

struct DomainMapping {
  const char* path = nullptr;
  const char* tool = nullptr;
  const char* alt_tool = nullptr;
  const char* alt_flag = nullptr;
  const char* action = nullptr;
  const char* conditional_flag = nullptr;
  const char* conditional_action = nullptr;
  const DomainParam* params = nullptr;
  std::size_t param_count = 0;
};

const DomainMapping* find_domain_mapping(std::string_view path);
const DomainMapping* find_generated_domain_mapping(std::string_view path);
const DomainMapping* find_special_domain_mapping(std::string_view path);
bool build_domain_params(const spec::OptionsView& options, const DomainMapping& mapping,
                         const std::vector<std::string>& positional,
                         std::vector<services::gcp::RequestParam>& out, std::string& error);
std::string domain_tool_name(const spec::OptionsView& options, const DomainMapping& mapping);

}  // namespace app
}  // namespace cli
}  // namespace gda
