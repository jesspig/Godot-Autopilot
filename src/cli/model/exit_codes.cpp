#include "model/exit_codes.hpp"

#include <cstddef>
#include <string_view>

namespace gda {
namespace cli {
namespace model {
namespace {

struct GcpMapping {
  int gcp_code;
  ExitCode exit_code;
};

constexpr GcpMapping kGcpMappings[] = {
    {0, ExitCode::kSuccess},        {1, ExitCode::kToolFailure},
    {6, ExitCode::kTransport},      {7, ExitCode::kTransport},
    {8, ExitCode::kTransport},      {9, ExitCode::kToolFailure},
    {10, ExitCode::kTransport},     {11, ExitCode::kTransport},
    {12, ExitCode::kTransport},     {13, ExitCode::kConfirmationRequired},
    {14, ExitCode::kToolFailure},   {15, ExitCode::kTransport},
    {16, ExitCode::kToolFailure},   {17, ExitCode::kToolFailure},
    {18, ExitCode::kToolFailure},   {19, ExitCode::kToolFailure},
    {-32000, ExitCode::kToolFailure}, {-32602, ExitCode::kToolFailure},
    {-32601, ExitCode::kToolFailure},
};

}  // namespace

int exit_value(ExitCode code) { return static_cast<int>(code); }

std::string_view error_code_name(ExitCode code) {
  switch (code) {
    case ExitCode::kSuccess:
      return "OK";
    case ExitCode::kToolFailure:
      return "TOOL_FAILURE";
    case ExitCode::kTransport:
      return "TRANSPORT_FAILURE";
    case ExitCode::kUsage:
      return "USAGE_ERROR";
    case ExitCode::kConfirmationRequired:
      return "CONFIRMATION_REQUIRED";
    case ExitCode::kInterrupted:
      return "INTERRUPTED";
  }
  return "TOOL_FAILURE";
}

std::string_view exit_code_meaning(ExitCode code) {
  switch (code) {
    case ExitCode::kSuccess:
      return "success";
    case ExitCode::kToolFailure:
      return "tool or business failure";
    case ExitCode::kTransport:
      return "transport or environment failure";
    case ExitCode::kUsage:
      return "usage error";
    case ExitCode::kConfirmationRequired:
      return "confirmation required";
    case ExitCode::kInterrupted:
      return "interrupted";
  }
  return "tool or business failure";
}

const std::vector<std::pair<int, int>>& gcp_exit_mappings() {
  static const std::vector<std::pair<int, int>> mappings = [] {
    std::vector<std::pair<int, int>> out;
    for (const GcpMapping& mapping : kGcpMappings) {
      out.emplace_back(mapping.gcp_code, static_cast<int>(mapping.exit_code));
    }
    return out;
  }();
  return mappings;
}

ExitCode exit_code_for_gcp_error(int gcp_code) {
  for (const GcpMapping& mapping : kGcpMappings) {
    if (mapping.gcp_code == gcp_code) return mapping.exit_code;
  }
  return ExitCode::kToolFailure;
}

ExitCode exit_code_from_value(int value) {
  switch (value) {
    case 0:
      return ExitCode::kSuccess;
    case 1:
      return ExitCode::kToolFailure;
    case 2:
      return ExitCode::kTransport;
    case 3:
      return ExitCode::kUsage;
    case 4:
      return ExitCode::kConfirmationRequired;
    case 130:
      return ExitCode::kInterrupted;
    default:
      return ExitCode::kToolFailure;
  }
}

}  // namespace model
}  // namespace cli
}  // namespace gda
