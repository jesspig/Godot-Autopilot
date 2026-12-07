#include "app/native.hpp"

#include <string>

#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/session/socket_channel.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

constexpr char kSuggestion[] =
    "Retry with --id or --project, or check that the editor is running with the plugin enabled.";
constexpr int kAuthTimeoutMillis = 1000;

}  // namespace

NativeCall native_call(const services::session::Endpoint& endpoint, std::string method,
                       const std::vector<services::gcp::RequestParam>& params, std::string instance_id,
                       int timeout_millis, const ChannelFactory& factory) {
  NativeCall call;
  std::string error;
  std::unique_ptr<services::session::Channel> channel;
  if (factory) {
    channel = factory(endpoint, kAuthTimeoutMillis * 5, error);
    if (!channel) {
      call.message =
          "native IPC connection failed (" + services::session::endpoint_label(endpoint) + "): " + error;
      call.suggestion = kSuggestion;
      return call;
    }
  } else {
    std::unique_ptr<services::session::SocketChannel> socket(new services::session::SocketChannel());
    if (!socket->connect(endpoint, kAuthTimeoutMillis * 5, error)) {
      call.message =
          "native IPC connection failed (" + services::session::endpoint_label(endpoint) + "): " + error;
      call.suggestion = kSuggestion;
      return call;
    }
    channel.reset(socket.release());
  }
  services::session::SessionLimits limits;
  limits.auth_timeout_millis = kAuthTimeoutMillis;
  limits.request_timeout_millis = timeout_millis > 0 ? timeout_millis : 30000;
  services::session::Session session(*channel, endpoint, limits);
  services::session::SessionError session_error;
  if (!session.authenticate(session_error)) {
    call.message = session_error.message;
    call.suggestion = session_error.suggestion;
    call.request_sent = session_error.request_sent;
    return call;
  }
  static std::uint64_t counter = 0;
  ++counter;
  const std::string id = "gda-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
                         std::to_string(counter);
  const std::string frame =
      services::gcp::build_request_frame(method, params, instance_id, limits.request_timeout_millis, id);
  std::string response_text;
  if (!session.request(frame, id, response_text, session_error)) {
    call.message = session_error.message;
    call.suggestion = session_error.suggestion;
    call.request_sent = session_error.request_sent;
    return call;
  }
  session.close();
  services::gcp::Response response;
  if (!services::gcp::parse_response(response_text, response)) {
    call.message = "the native IPC server returned a frame that is not valid JSON.";
    call.suggestion = kSuggestion;
    return call;
  }
  std::string failure;
  if (services::gcp::response_failed(response, failure)) {
    call.message = failure;
    call.suggestion = kSuggestion;
    call.request_sent = true;
    return call;
  }
  model::JsonValue result;
  if (!services::gcp::extract_result(response, result)) {
    call.message = "the native " + method + " response is malformed.";
    call.suggestion = kSuggestion;
    return call;
  }
  call.ok = true;
  call.exit_code = 0;
  call.result = std::move(result);
  return call;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
