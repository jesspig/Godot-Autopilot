#include "services/session/socket_channel.hpp"

#include <cstddef>
#include <string>

namespace gda {
namespace cli {
namespace services {
namespace session {
namespace {

constexpr std::size_t kReadChunkBytes = 65536;

}  // namespace

SocketChannel::~SocketChannel() { close(); }

bool SocketChannel::connect(const Endpoint& endpoint, int timeout_millis, std::string& error) {
  error.clear();
  gda::cli::platform::net_startup();
  gda::cli::platform::SocketHandle handle = gda::cli::platform::net_invalid_handle();
  gda::cli::platform::NetStatus status;
  if (endpoint.kind == EndpointKind::kTcp) {
    status = gda::cli::platform::net_connect_tcp(endpoint.host, endpoint.port, timeout_millis, handle);
  } else if (endpoint.kind == EndpointKind::kPipe) {
    status = gda::cli::platform::net_connect_pipe(endpoint.name, timeout_millis, handle);
  } else {
    status = gda::cli::platform::net_connect_unix(endpoint.path, timeout_millis, handle);
  }
  if (!gda::cli::platform::net_ok(status)) {
    error = status.message.empty() ? std::string("connection failed") : status.message;
    return false;
  }
  handle_ = handle;
  connected_ = true;
  return true;
}

bool SocketChannel::write_all(std::string_view bytes, std::string& error) {
  error.clear();
  if (!connected_) {
    error = "the native IPC channel is not connected";
    return false;
  }
  const gda::cli::platform::NetStatus status = gda::cli::platform::net_send_all(handle_, bytes);
  if (!gda::cli::platform::net_ok(status)) {
    error = status.message.empty() ? std::string("send failed") : status.message;
    return false;
  }
  return true;
}

bool SocketChannel::read_some(std::string& out, int timeout_millis, bool& closed, std::string& error) {
  out.clear();
  closed = false;
  error.clear();
  if (!connected_) {
    closed = true;
    return false;
  }
  bool readable = false;
  const gda::cli::platform::NetStatus wait =
      gda::cli::platform::net_wait_readable(handle_, timeout_millis, readable);
  if (wait.error == gda::cli::platform::NetError::kTimeout) return true;
  if (!gda::cli::platform::net_ok(wait)) {
    error = wait.message.empty() ? std::string("wait failed") : wait.message;
    return false;
  }
  char buffer[kReadChunkBytes];
  std::size_t received = 0;
  const gda::cli::platform::NetStatus status =
      gda::cli::platform::net_recv(handle_, buffer, sizeof(buffer), received);
  if (status.error == gda::cli::platform::NetError::kPeerClosed) {
    closed = true;
    return false;
  }
  if (!gda::cli::platform::net_ok(status)) {
    error = status.message.empty() ? std::string("receive failed") : status.message;
    return false;
  }
  out.assign(buffer, received);
  return true;
}

void SocketChannel::close() {
  if (connected_) {
    gda::cli::platform::net_close(handle_);
    handle_ = gda::cli::platform::net_invalid_handle();
    connected_ = false;
  }
}

}  // namespace session
}  // namespace services
}  // namespace cli
}  // namespace gda
