#pragma once

#include <string_view>
#include <utility>
#include <vector>

namespace gda {
namespace cli {
namespace model {

enum class ExitCode : int {
  kSuccess = 0,
  kToolFailure = 1,
  kTransport = 2,
  kUsage = 3,
  kConfirmationRequired = 4,
  kInterrupted = 130,
};

int exit_value(ExitCode code);
std::string_view error_code_name(ExitCode code);
std::string_view exit_code_meaning(ExitCode code);
ExitCode exit_code_for_gcp_error(int gcp_code);
const std::vector<std::pair<int, int>>& gcp_exit_mappings();
ExitCode exit_code_from_value(int value);

}  // namespace model
}  // namespace cli
}  // namespace gda
