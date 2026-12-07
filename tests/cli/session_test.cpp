#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "platform/net.hpp"
#include "services/session/session.hpp"
#include "services/session/socket_channel.hpp"

namespace {

using namespace gda::cli::services::session;

std::string frame_of(const std::string& payload) { return encode_frame(payload); }

class ScriptChannel : public Channel {
 public:
  std::vector<std::string> script;
  std::vector<std::string> writes;
  bool closed = false;
  bool closed_by_peer = false;

  bool write_all(std::string_view bytes, std::string& error) override {
    error.clear();
    writes.push_back(std::string(bytes));
    return true;
  }

  bool read_some(std::string& out, int timeout_millis, bool& peer_closed, std::string& error) override {
    error.clear();
    peer_closed = false;
    (void)timeout_millis;
    if (closed_by_peer) {
      peer_closed = true;
      return false;
    }
    if (script.empty()) {
      out.clear();
      return true;
    }
    out = script.front();
    script.erase(script.begin());
    return true;
  }

  void close() override { closed = true; }
};

Endpoint tcp_endpoint() {
  Endpoint endpoint;
  endpoint.kind = EndpointKind::kTcp;
  endpoint.host = "127.0.0.1";
  endpoint.port = 6505;
  endpoint.token = "token-1";
  return endpoint;
}

SessionLimits fast_limits() {
  SessionLimits limits;
  limits.auth_timeout_millis = 30;
  limits.request_timeout_millis = 30;
  return limits;
}

constexpr char kAuthOk[] = R"({"v":1,"kind":"auth_response","id":"auth-1","status":"ok","error":0,"error_message":""})";
constexpr char kRequestFrame[] = R"({"v":1,"kind":"request","id":"req-1","method":"editor.status","params":[]})";

}  // namespace

TEST(SessionFrames, EncodesLengthPrefixedPayload) {
  const std::string frame = encode_frame("abc");
  ASSERT_EQ(frame.size(), 7u);
  EXPECT_EQ(static_cast<unsigned char>(frame[0]), 0u);
  EXPECT_EQ(static_cast<unsigned char>(frame[1]), 0u);
  EXPECT_EQ(static_cast<unsigned char>(frame[2]), 0u);
  EXPECT_EQ(static_cast<unsigned char>(frame[3]), 3u);
  EXPECT_EQ(frame.substr(4), "abc");
}

TEST(SessionFrames, BuildsTheAuthFrame) {
  std::string frame;
  ASSERT_TRUE(build_auth_frame("tok", "auth-1", frame));
  EXPECT_EQ(frame, R"({"v":1,"kind":"auth","id":"auth-1","params":{"gda_token":"tok"}})");
}

TEST(SessionAuth, AcceptsOkStatus) {
  ScriptChannel channel;
  channel.script.push_back(frame_of(kAuthOk));
  Session session(channel, tcp_endpoint(), fast_limits());
  SessionError error;
  ASSERT_TRUE(session.authenticate(error)) << error.message;
  EXPECT_TRUE(session.authenticated());
  ASSERT_EQ(channel.writes.size(), 1u);
  EXPECT_TRUE(channel.writes[0].find(R"("kind":"auth")") != std::string::npos);
}

TEST(SessionAuth, ReportsFailureCodeAndMessage) {
  ScriptChannel channel;
  channel.script.push_back(frame_of(
      R"({"v":1,"kind":"auth_response","id":"auth-1","status":"error","error":7,"error_message":"bad token"})"));
  Session session(channel, tcp_endpoint(), fast_limits());
  SessionError error;
  EXPECT_FALSE(session.authenticate(error));
  EXPECT_EQ(error.message, "native IPC authentication failed (code 7): bad token.");
  EXPECT_FALSE(error.request_sent);
  EXPECT_TRUE(error.retryable);
  EXPECT_FALSE(session.authenticated());
}

TEST(SessionAuth, TimesOut) {
  ScriptChannel channel;
  Session session(channel, tcp_endpoint(), fast_limits());
  SessionError error;
  EXPECT_FALSE(session.authenticate(error));
  EXPECT_EQ(error.message, "native IPC authentication timed out after 30 ms (tcp 127.0.0.1:6505).");
}

TEST(SessionAuth, RejectsOversizedPreAuthFrames) {
  ScriptChannel channel;
  std::string header;
  header.push_back('\0');
  header.push_back('\0');
  header.push_back('\x20');
  header.push_back('\x01');
  channel.script.push_back(header);
  Session session(channel, tcp_endpoint(), fast_limits());
  SessionError error;
  EXPECT_FALSE(session.authenticate(error));
  EXPECT_EQ(error.message, "the native IPC response exceeds the 8 KiB pre-auth frame limit.");
  EXPECT_TRUE(channel.closed);
}

TEST(SessionAuth, RejectsMalformedJsonFrames) {
  ScriptChannel channel;
  channel.script.push_back(frame_of("{not json"));
  Session session(channel, tcp_endpoint(), fast_limits());
  SessionError error;
  EXPECT_FALSE(session.authenticate(error));
  EXPECT_EQ(error.message, "the native IPC server returned a frame that is not valid JSON.");
}

TEST(SessionRequest, MatchesByIdAndStripsResponsePrefix) {
  ScriptChannel channel;
  channel.script.push_back(frame_of(kAuthOk));
  channel.script.push_back(frame_of(R"({"v":1,"kind":"response","id":"unrelated","status":"ok"})"));
  const std::string expected = R"({"v":1,"kind":"response","id":"r-req-1","status":"ok"})";
  channel.script.push_back(frame_of(expected));
  Session session(channel, tcp_endpoint(), fast_limits());
  SessionError error;
  ASSERT_TRUE(session.authenticate(error)) << error.message;
  std::string response;
  ASSERT_TRUE(session.request(kRequestFrame, "req-1", response, error)) << error.message;
  EXPECT_EQ(response, expected);
  EXPECT_EQ(channel.writes.size(), 2u);
  EXPECT_EQ(session.frames_received(), 3u);
}

TEST(SessionRequest, TimesOutWithoutResending) {
  ScriptChannel channel;
  channel.script.push_back(frame_of(kAuthOk));
  Session session(channel, tcp_endpoint(), fast_limits());
  SessionError error;
  ASSERT_TRUE(session.authenticate(error)) << error.message;
  std::string response;
  EXPECT_FALSE(session.request(kRequestFrame, "req-1", response, error));
  EXPECT_EQ(error.message,
            "the native request timed out after 30 ms (tcp 127.0.0.1:6505); it was not retried.");
  EXPECT_TRUE(error.request_sent);
  EXPECT_EQ(channel.writes.size(), 2u);
}

TEST(SessionRequest, ReportsClosedConnectionAsSent) {
  ScriptChannel channel;
  channel.script.push_back(frame_of(kAuthOk));
  Session session(channel, tcp_endpoint(), fast_limits());
  SessionError error;
  ASSERT_TRUE(session.authenticate(error)) << error.message;
  channel.closed_by_peer = true;
  std::string response;
  EXPECT_FALSE(session.request(kRequestFrame, "req-1", response, error));
  EXPECT_EQ(error.message,
            "native IPC connection closed (tcp 127.0.0.1:6505). The request req-1 had already been sent; "
            "the result is unknown and it was not retried.");
  EXPECT_TRUE(error.request_sent);
  EXPECT_EQ(channel.writes.size(), 2u);
}

TEST(SessionRequest, RefusesWhenTheSessionIsNotOpen) {
  ScriptChannel channel;
  Session session(channel, tcp_endpoint(), fast_limits());
  SessionError error;
  std::string response;
  EXPECT_FALSE(session.request(kRequestFrame, "req-1", response, error));
  EXPECT_EQ(error.message, "the native IPC session is not open.");
  EXPECT_TRUE(channel.writes.empty());
}

TEST(SessionSocket, AuthenticatesAndExchangesFramesOverLoopback) {
  std::uint16_t port = 0;
  gda::cli::platform::SocketHandle listener = gda::cli::platform::net_invalid_handle();
  const gda::cli::platform::NetStatus listen = gda::cli::platform::net_listen_loopback(port, listener);
  ASSERT_TRUE(gda::cli::platform::net_ok(listen)) << listen.message;

  Endpoint endpoint;
  endpoint.kind = EndpointKind::kTcp;
  endpoint.host = "127.0.0.1";
  endpoint.port = port;
  endpoint.token = "token-1";

  SocketChannel channel;
  std::string error_text;
  ASSERT_TRUE(channel.connect(endpoint, 2000, error_text)) << error_text;

  gda::cli::platform::SocketHandle peer = gda::cli::platform::net_invalid_handle();
  const gda::cli::platform::NetStatus accepted = gda::cli::platform::net_accept(listener, 2000, peer);
  ASSERT_TRUE(gda::cli::platform::net_ok(accepted)) << accepted.message;

  const std::string auth_response = frame_of(kAuthOk);
  const gda::cli::platform::NetStatus sent_auth =
      gda::cli::platform::net_send_all(peer, auth_response);
  ASSERT_TRUE(gda::cli::platform::net_ok(sent_auth)) << sent_auth.message;

  Session session(channel, endpoint, SessionLimits());
  SessionError error;
  ASSERT_TRUE(session.authenticate(error)) << error.message;

  const std::string response_frame = frame_of(R"({"v":1,"kind":"response","id":"r-req-1","status":"ok"})");
  const gda::cli::platform::NetStatus sent_response =
      gda::cli::platform::net_send_all(peer, response_frame);
  ASSERT_TRUE(gda::cli::platform::net_ok(sent_response)) << sent_response.message;

  std::string response;
  ASSERT_TRUE(session.request(kRequestFrame, "req-1", response, error)) << error.message;
  EXPECT_EQ(session.frames_received(), 2u);

  std::string received;
  char buffer[4096];
  for (int attempt = 0; attempt < 50; ++attempt) {
    std::size_t count = 0;
    const gda::cli::platform::NetStatus status =
        gda::cli::platform::net_recv(peer, buffer, sizeof(buffer), count);
    if (!gda::cli::platform::net_ok(status)) break;
    received.append(buffer, count);
    if (received.find(R"("kind":"request")") != std::string::npos) break;
  }
  EXPECT_TRUE(received.find(R"("kind":"auth")") != std::string::npos);
  EXPECT_TRUE(received.find(R"("method":"editor.status")") != std::string::npos);

  session.close();
  gda::cli::platform::net_close(peer);
  gda::cli::platform::net_close(listener);
}
