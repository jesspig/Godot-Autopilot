#pragma once

#include <string>
#include <vector>

#include "model/json_value.hpp"
#include "services/gcp/request.hpp"
#include "services/session/session.hpp"

namespace gda {
namespace cli {
namespace app {

struct NativeCall {
  bool ok = false;
  int exit_code = 2;
  std::string message;
  std::string suggestion;
  bool request_sent = false;
  model::JsonValue result;
};

NativeCall native_call(const services::session::Endpoint& endpoint, std::string method,
                       const std::vector<services::gcp::RequestParam>& params, std::string instance_id,
                       int timeout_millis);

}  // namespace app
}  // namespace cli
}  // namespace gda
