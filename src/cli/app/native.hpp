#pragma once

#include <functional>
#include <memory>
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

using ChannelFactory = std::function<std::unique_ptr<services::session::Channel>(
    const services::session::Endpoint&, int, std::string&)>;

NativeCall native_call(const services::session::Endpoint& endpoint, std::string method,
                       const std::vector<services::gcp::RequestParam>& params, std::string instance_id,
                       int timeout_millis, const ChannelFactory& factory = ChannelFactory());
NativeCall native_tool_call(const services::session::Endpoint& endpoint, std::string_view tool,
                            const std::vector<services::gcp::RequestParam>& params, std::string instance_id,
                            int timeout_millis, const ChannelFactory& factory = ChannelFactory());

}  // namespace app
}  // namespace cli
}  // namespace gda
