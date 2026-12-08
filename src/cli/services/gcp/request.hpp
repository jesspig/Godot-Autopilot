#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace services {
namespace gcp {

struct RequestParam {
  std::string key;
  std::string value;
  std::string typed_value;
};

struct Response {
  std::string status;
  std::string method;
  int error = 0;
  std::string error_message;
  model::JsonValue payload;
};

std::string make_traceparent();
std::string build_request_frame(std::string_view method, const std::vector<RequestParam>& params,
                                std::string_view instance_id, int timeout_millis, std::string_view id);
bool parse_response(std::string_view frame, Response& out);
bool extract_result(const Response& response, model::JsonValue& out);
bool response_failed(const Response& response, std::string& message);

}  // namespace gcp
}  // namespace services
}  // namespace cli
}  // namespace gda
