#pragma once

#include <string>
#include <string_view>

#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace model {

struct ExtractOptions {
  bool raw = false;
  bool project_results = false;
};

struct ExtractResult {
  JsonValue display;
  bool tool_failed = false;
  std::string failure_message;
};

enum class ExtractStatus {
  kOk,
  kMissingContent,
  kInvalidPayload,
  kNoContent,
};

ExtractStatus extract_payload(const JsonValue& envelope, const ExtractOptions& options,
                              ExtractResult& result, std::string& error_message);
std::size_t base64_decoded_size(std::string_view text);
std::string redact_image_data(std::string_view base64);

}  // namespace model
}  // namespace cli
}  // namespace gda
