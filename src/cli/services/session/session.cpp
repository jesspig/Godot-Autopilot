#include "services/session/session.hpp"

#include <cstdint>
#include <string>
#include <utility>

#include "model/json_parse.hpp"
#include "model/json_text.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"

namespace gda {
namespace cli {
namespace services {
namespace session {
namespace {

constexpr char kSuggestion[] =
    "Retry with --id or --project, or check that the editor is running with the plugin enabled.";
constexpr char kProtocolVersion = 1;

std::string json_string(std::string_view value) {
  std::string out;
  gda::cli::json::append_string(out, value);
  return out;
}

bool parse_frame_json(const std::string& frame, gda::cli::model::JsonValue& out) {
  std::string error;
  return gda::cli::model::parse_json(frame, out, error);
}

std::string string_field(const gda::cli::model::JsonValue& value, std::string_view key) {
  const gda::cli::model::JsonValue* field = value.find(key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

double number_field(const gda::cli::model::JsonValue& value, std::string_view key) {
  const gda::cli::model::JsonValue* field = value.find(key);
  if (field == nullptr || !field->is_number()) return 0.0;
  return field->as_number();
}

}  // namespace

std::string endpoint_label(const Endpoint& endpoint) {
  if (endpoint.kind == EndpointKind::kTcp) {
    return "tcp " + (endpoint.host.empty() ? std::string("127.0.0.1") : endpoint.host) + ":" +
           std::to_string(endpoint.port);
  }
  if (endpoint.kind == EndpointKind::kPipe) return "pipe " + endpoint.name;
  return "socket " + endpoint.path;
}

std::string encode_frame(std::string_view payload) {
  std::string frame;
  const std::uint32_t size = static_cast<std::uint32_t>(payload.size());
  frame.push_back(static_cast<char>((size >> 24) & 0xFF));
  frame.push_back(static_cast<char>((size >> 16) & 0xFF));
  frame.push_back(static_cast<char>((size >> 8) & 0xFF));
  frame.push_back(static_cast<char>(size & 0xFF));
  frame.append(payload);
  return frame;
}

bool build_auth_frame(std::string_view token, std::string_view id, std::string& out) {
  out.clear();
  out += "{\"v\":";
  out += std::to_string(static_cast<int>(kProtocolVersion));
  out += ",\"kind\":\"auth\",\"id\":";
  out += json_string(id);
  out += ",\"params\":{\"gda_token\":";
  out += json_string(token);
  out += "}}";
  return true;
}

Session::Session(Channel& channel, Endpoint endpoint, SessionLimits limits)
    : channel_(channel), endpoint_(std::move(endpoint)), limits_(limits) {}

void Session::fail_connection(SessionError& error, const std::string& detail) const {
  error.failed = true;
  error.retryable = true;
  error.message = "native IPC connection failed (" + endpoint_label(endpoint_) + "): " + detail;
  error.suggestion = kSuggestion;
}

void Session::fail_closed(SessionError& error, std::string_view request_id, bool request_phase) const {
  error.failed = true;
  error.retryable = true;
  error.message = "native IPC connection closed (" + endpoint_label(endpoint_) + ").";
  if (request_phase) {
    error.request_sent = true;
    error.message += " The request ";
    error.message += std::string(request_id);
    error.message += " had already been sent; the result is unknown and it was not retried.";
  }
  error.suggestion = kSuggestion;
}

bool Session::send(std::string_view payload, bool request_phase, SessionError& error) {
  const std::string frame = encode_frame(payload);
  std::string write_error;
  if (channel_.write_all(frame, write_error)) return true;
  if (request_phase) {
    error.failed = true;
    error.retryable = true;
    error.request_sent = true;
    error.message = "native IPC connection failed (" + endpoint_label(endpoint_) + "): " + write_error;
    error.suggestion = kSuggestion;
    return false;
  }
  fail_connection(error, write_error);
  return false;
}

bool Session::read_frame(bool pre_auth, std::string& frame, std::int64_t deadline_millis,
                         SessionError& error) {
  const std::size_t limit = pre_auth ? limits_.max_pre_auth_frame_bytes : limits_.max_frame_bytes;
  for (;;) {
    while (buffer_.size() >= 4) {
      const std::uint32_t size = (static_cast<std::uint32_t>(static_cast<unsigned char>(buffer_[0])) << 24) |
                                 (static_cast<std::uint32_t>(static_cast<unsigned char>(buffer_[1])) << 16) |
                                 (static_cast<std::uint32_t>(static_cast<unsigned char>(buffer_[2])) << 8) |
                                 static_cast<std::uint32_t>(static_cast<unsigned char>(buffer_[3]));
      if (size > limit) {
        error.failed = true;
        error.retryable = true;
        if (pre_auth) {
          error.message = "the native IPC response exceeds the 8 KiB pre-auth frame limit.";
        } else {
          error.message = "the native IPC response exceeds the 4 MiB frame limit.";
        }
        closed_ = true;
        channel_.close();
        return false;
      }
      if (buffer_.size() - 4 < size) break;
      frame = buffer_.substr(4, size);
      buffer_.erase(0, 4 + size);
      ++frames_received_;
      return true;
    }
    const std::int64_t remaining = deadline_millis - gda::cli::platform::clock_monotonic_millis();
    if (remaining <= 0) {
      error.failed = true;
      error.retryable = true;
      if (pre_auth) {
        error.message = "native IPC authentication timed out after " + std::to_string(limits_.auth_timeout_millis) +
                        " ms (" + endpoint_label(endpoint_) + ").";
      } else {
        error.message = "the native request timed out after " + std::to_string(limits_.request_timeout_millis) +
                        " ms (" + endpoint_label(endpoint_) + "); it was not retried.";
        error.request_sent = true;
      }
      return false;
    }
    std::string chunk;
    bool closed = false;
    std::string read_error;
    if (!channel_.read_some(chunk, static_cast<int>(remaining), closed, read_error)) {
      if (closed) {
        closed_ = true;
        fail_closed(error, std::string(), false);
      } else {
        fail_connection(error, read_error);
      }
      return false;
    }
    buffer_ += chunk;
  }
}

bool Session::authenticate(SessionError& error) {
  error = SessionError();
  std::string frame;
  build_auth_frame(endpoint_.token, "auth-1", frame);
  if (!send(frame, false, error)) return false;
  const std::int64_t deadline = gda::cli::platform::clock_monotonic_millis() + limits_.auth_timeout_millis;
  for (;;) {
    std::string incoming;
    if (!read_frame(true, incoming, deadline, error)) return false;
    gda::cli::model::JsonValue parsed;
    if (!parse_frame_json(incoming, parsed)) {
      error.failed = true;
      error.retryable = true;
      error.message = "the native IPC server returned a frame that is not valid JSON.";
      return false;
    }
    if (string_field(parsed, "kind") != "auth_response") continue;
    const std::string status = string_field(parsed, "status");
    if (status == "ok") {
      authenticated_ = true;
      return true;
    }
    const double code = number_field(parsed, "error");
    const std::string detail = string_field(parsed, "error_message");
    error.failed = true;
    error.retryable = true;
    error.message = "native IPC authentication failed (code " + std::to_string(static_cast<int>(code)) + ")" +
                    (detail.empty() ? "" : ": " + detail) + ".";
    return false;
  }
}

bool Session::request(std::string_view request_json, std::string_view request_id,
                      std::string& response_text, SessionError& error) {
  error = SessionError();
  response_text.clear();
  if (!authenticated_ || closed_) {
    error.failed = true;
    error.message = "the native IPC session is not open.";
    return false;
  }
  if (!send(request_json, true, error)) return false;
  const std::int64_t deadline = gda::cli::platform::clock_monotonic_millis() + limits_.request_timeout_millis;
  for (;;) {
    std::string incoming;
    if (!read_frame(false, incoming, deadline, error)) {
      if (error.message.find("timed out") != std::string::npos) return false;
      error.request_sent = true;
      error.message += " The request " + std::string(request_id) +
                       " had already been sent; the result is unknown and it was not retried.";
      return false;
    }
    gda::cli::model::JsonValue parsed;
    if (!parse_frame_json(incoming, parsed)) {
      error.failed = true;
      error.retryable = true;
      error.request_sent = true;
      error.message = "the native IPC server returned a frame that is not valid JSON. The request " +
                      std::string(request_id) +
                      " had already been sent; the result is unknown and it was not retried.";
      return false;
    }
    if (string_field(parsed, "kind") == "auth_response") continue;
    std::string id = string_field(parsed, "id");
    if (id.empty()) continue;
    if (id.rfind("r-", 0) == 0) id = id.substr(2);
    if (id != request_id) continue;
    response_text = incoming;
    return true;
  }
}

void Session::close() {
  if (!closed_) {
    closed_ = true;
    channel_.close();
  }
}

}  // namespace session
}  // namespace services
}  // namespace cli
}  // namespace gda
