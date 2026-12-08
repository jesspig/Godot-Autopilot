#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace gda {
namespace cli {
namespace platform {

struct SocketHandle {
  std::intptr_t value;
};

enum class NetError {
  kNone,
  kStartupFailed,
  kResolveFailed,
  kConnectionRefused,
  kTimeout,
  kPeerClosed,
  kUnsupported,
  kOther,
};

struct NetStatus {
  NetError error = NetError::kNone;
  std::string message;
};

bool net_ok(const NetStatus& status);
SocketHandle net_invalid_handle();
void net_startup();
void net_shutdown();
NetStatus net_connect_tcp(std::string_view host, std::uint16_t port, int timeout_millis, SocketHandle& out);
NetStatus net_connect_unix(std::string_view path, int timeout_millis, SocketHandle& out);
NetStatus net_connect_pipe(std::string_view name, int timeout_millis, SocketHandle& out);
NetStatus net_listen_loopback(std::uint16_t& port, SocketHandle& listener);
NetStatus net_accept(SocketHandle listener, int timeout_millis, SocketHandle& out);
NetStatus net_local_port(SocketHandle handle, std::uint16_t& port);
NetStatus net_wait_readable(SocketHandle handle, int timeout_millis, bool& readable);
NetStatus net_send_all(SocketHandle handle, std::string_view bytes);
NetStatus net_recv(SocketHandle handle, char* buffer, std::size_t capacity, std::size_t& received);
void net_close(SocketHandle handle);

}  // namespace platform
}  // namespace cli
}  // namespace gda
