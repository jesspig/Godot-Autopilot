#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace gda {
namespace cli {
namespace services {
namespace session {

enum class EndpointKind { kTcp, kUnix, kPipe };

struct Endpoint {
  EndpointKind kind = EndpointKind::kTcp;
  std::string host = "127.0.0.1";
  std::uint16_t port = 0;
  std::string path;
  std::string name;
  std::string token;
};

std::string endpoint_label(const Endpoint& endpoint);

struct SessionLimits {
  std::size_t max_frame_bytes = 4u * 1024u * 1024u;
  std::size_t max_pre_auth_frame_bytes = 8192u;
  int request_timeout_millis = 30000;
  int auth_timeout_millis = 1000;
};

struct SessionError {
  bool failed = false;
  std::string message;
  std::string suggestion;
  bool request_sent = false;
  bool retryable = false;
};

class Channel {
 public:
  virtual ~Channel() = default;
  virtual bool write_all(std::string_view bytes, std::string& error) = 0;
  virtual bool read_some(std::string& out, int timeout_millis, bool& closed, std::string& error) = 0;
  virtual void close() = 0;
};

std::string encode_frame(std::string_view payload);
bool build_auth_frame(std::string_view token, std::string_view id, std::string& out);

class Session {
 public:
  Session(Channel& channel, Endpoint endpoint, SessionLimits limits);

  bool authenticate(SessionError& error);
  bool request(std::string_view request_json, std::string_view request_id, std::string& response_text,
               SessionError& error);
  void close();

  bool authenticated() const { return authenticated_; }
  std::size_t frames_received() const { return frames_received_; }

 private:
  bool read_frame(bool pre_auth, std::string& frame, std::int64_t deadline_millis, SessionError& error);
  bool drain_frames(bool pre_auth, std::int64_t deadline_millis, std::string_view request_id,
                    bool request_phase, std::string& response_text, SessionError& error);
  bool send(std::string_view payload, bool request_phase, SessionError& error);
  void fail_connection(SessionError& error, const std::string& detail) const;
  void fail_closed(SessionError& error, std::string_view request_id, bool request_phase) const;

  Channel& channel_;
  Endpoint endpoint_;
  SessionLimits limits_;
  std::string buffer_;
  bool authenticated_ = false;
  bool closed_ = false;
  std::size_t frames_received_ = 0;
};

}  // namespace session
}  // namespace services
}  // namespace cli
}  // namespace gda
