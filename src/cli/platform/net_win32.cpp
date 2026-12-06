#include "platform/net.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include <afunix.h>

namespace gda {
namespace cli {
namespace platform {
namespace {

bool g_started = false;
bool g_startup_failed = false;

int to_native_timeout(int timeout_millis) {
  return timeout_millis < 0 ? -1 : timeout_millis;
}

NetStatus make_status(NetError error, std::string message) {
  NetStatus status;
  status.error = error;
  status.message = std::move(message);
  return status;
}

NetStatus classify(int code, std::string_view context) {
  const std::string message = std::string(context) + ": win32 socket error " + std::to_string(code);
  if (code == WSAECONNREFUSED) return make_status(NetError::kConnectionRefused, message);
  if (code == WSAETIMEDOUT) return make_status(NetError::kTimeout, message);
  if (code == WSAECONNRESET || code == WSAECONNABORTED || code == WSAENOTCONN) {
    return make_status(NetError::kPeerClosed, message);
  }
  return make_status(NetError::kOther, message);
}

bool ensure_startup(NetStatus& status) {
  if (g_started) return true;
  if (g_startup_failed) {
    status = make_status(NetError::kStartupFailed, "WSAStartup previously failed");
    return false;
  }
  WSADATA data;
  const int result = WSAStartup(MAKEWORD(2, 2), &data);
  if (result != 0) {
    g_startup_failed = true;
    status = classify(result, "WSAStartup");
    return false;
  }
  g_started = true;
  return true;
}

NetStatus wait_connect(SOCKET handle, int timeout_millis) {
  fd_set write_set;
  fd_set error_set;
  FD_ZERO(&write_set);
  FD_ZERO(&error_set);
  FD_SET(handle, &write_set);
  FD_SET(handle, &error_set);
  const int clamped = timeout_millis < 0 ? 2147483 : timeout_millis;
  timeval timeout;
  timeout.tv_sec = clamped / 1000;
  timeout.tv_usec = static_cast<long>((clamped % 1000) * 1000);
  const int ready = select(0, nullptr, &write_set, &error_set, &timeout);
  if (ready == 0) return make_status(NetError::kTimeout, "connect timed out");
  if (ready == SOCKET_ERROR) return classify(WSAGetLastError(), "select");
  int detail = 0;
  int length = static_cast<int>(sizeof(detail));
  if (getsockopt(handle, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&detail), &length) != 0) {
    return classify(WSAGetLastError(), "getsockopt");
  }
  if (detail != 0) return classify(detail, "connect");
  return make_status(NetError::kNone, std::string());
}


NetStatus connect_ipv4(const sockaddr* address, int address_length, int timeout_millis, SocketHandle& out) {
  NetStatus status;
  if (!ensure_startup(status)) return status;
  SOCKET handle = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (handle == INVALID_SOCKET) return classify(WSAGetLastError(), "socket");
  u_long non_blocking = 1;
  if (ioctlsocket(handle, FIONBIO, &non_blocking) == SOCKET_ERROR) {
    const NetStatus failure = classify(WSAGetLastError(), "ioctlsocket");
    closesocket(handle);
    return failure;
  }
  const int result = ::connect(handle, address, address_length);
  if (result == SOCKET_ERROR) {
    const int code = WSAGetLastError();
    if (code != WSAEWOULDBLOCK && code != WSAEINPROGRESS) {
      closesocket(handle);
      return classify(code, "connect");
    }
    status = wait_connect(handle, timeout_millis);
    if (!net_ok(status)) {
      closesocket(handle);
      return status;
    }
  }
  u_long blocking = 0;
  ioctlsocket(handle, FIONBIO, &blocking);
  out.value = static_cast<std::intptr_t>(handle);
  return make_status(NetError::kNone, std::string());
}

}  // namespace

bool net_ok(const NetStatus& status) { return status.error == NetError::kNone; }

SocketHandle net_invalid_handle() { return SocketHandle{-1}; }

void net_startup() {
  NetStatus status;
  ensure_startup(status);
}

void net_shutdown() {
  if (g_started) {
    WSACleanup();
    g_started = false;
  }
}

NetStatus net_connect_tcp(std::string_view host, std::uint16_t port, int timeout_millis, SocketHandle& out) {
  NetStatus status;
  if (!ensure_startup(status)) return status;
  addrinfo hints;
  std::memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_protocol = IPPROTO_TCP;
  const std::string host_text(host);
  const std::string port_text = std::to_string(port);
  addrinfo* results = nullptr;
  const int resolved = getaddrinfo(host_text.c_str(), port_text.c_str(), &hints, &results);
  if (resolved != 0 || results == nullptr) {
    return make_status(NetError::kResolveFailed, "cannot resolve host: " + host_text);
  }
  NetStatus last = make_status(NetError::kOther, "no usable address");
  for (addrinfo* entry = results; entry != nullptr; entry = entry->ai_next) {
    last = connect_ipv4(entry->ai_addr, static_cast<int>(entry->ai_addrlen), timeout_millis, out);
    if (net_ok(last)) break;
  }
  freeaddrinfo(results);
  return last;
}

NetStatus net_connect_unix(std::string_view path, int timeout_millis, SocketHandle& out) {
  NetStatus status;
  if (!ensure_startup(status)) return status;
  SOCKET handle = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (handle == INVALID_SOCKET) {
    return make_status(NetError::kUnsupported, "AF_UNIX sockets are unavailable on this Windows build");
  }
  sockaddr_un address;
  std::memset(&address, 0, sizeof(address));
  address.sun_family = AF_UNIX;
  if (path.size() >= sizeof(address.sun_path)) {
    closesocket(handle);
    return make_status(NetError::kUnsupported, "unix socket path is too long");
  }
  std::memcpy(address.sun_path, path.data(), path.size());
  u_long non_blocking = 1;
  ioctlsocket(handle, FIONBIO, &non_blocking);
  const int result = ::connect(handle, reinterpret_cast<sockaddr*>(&address), sizeof(address));
  if (result == SOCKET_ERROR) {
    const int code = WSAGetLastError();
    if (code != WSAEWOULDBLOCK) {
      closesocket(handle);
      return classify(code, "connect unix");
    }
    status = wait_connect(handle, timeout_millis);
    if (!net_ok(status)) {
      closesocket(handle);
      return status;
    }
  }
  u_long blocking = 0;
  ioctlsocket(handle, FIONBIO, &blocking);
  out.value = static_cast<std::intptr_t>(handle);
  return make_status(NetError::kNone, std::string());
}

NetStatus net_connect_pipe(std::string_view name, int timeout_millis, SocketHandle& out) {
  (void)name;
  (void)timeout_millis;
  (void)out;
  return make_status(NetError::kUnsupported, "named pipe endpoints are not used by the native control plane");
}

NetStatus net_listen_loopback(std::uint16_t& port, SocketHandle& listener) {
  NetStatus status;
  if (!ensure_startup(status)) return status;
  SOCKET handle = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (handle == INVALID_SOCKET) return classify(WSAGetLastError(), "socket");
  sockaddr_in address;
  std::memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = 0;
  if (::bind(handle, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR) {
    const NetStatus failure = classify(WSAGetLastError(), "bind");
    closesocket(handle);
    return failure;
  }
  if (::listen(handle, 8) == SOCKET_ERROR) {
    const NetStatus failure = classify(WSAGetLastError(), "listen");
    closesocket(handle);
    return failure;
  }
  int length = static_cast<int>(sizeof(address));
  if (getsockname(handle, reinterpret_cast<sockaddr*>(&address), &length) == SOCKET_ERROR) {
    const NetStatus failure = classify(WSAGetLastError(), "getsockname");
    closesocket(handle);
    return failure;
  }
  port = ntohs(address.sin_port);
  listener.value = static_cast<std::intptr_t>(handle);
  return make_status(NetError::kNone, std::string());
}

NetStatus net_accept(SocketHandle listener, int timeout_millis, SocketHandle& out) {
  WSAPOLLFD entry;
  entry.fd = static_cast<SOCKET>(listener.value);
  entry.events = POLLIN;
  entry.revents = 0;
  const int ready = WSAPoll(&entry, 1, to_native_timeout(timeout_millis));
  if (ready == 0) return make_status(NetError::kTimeout, "accept timed out");
  if (ready == SOCKET_ERROR) return classify(WSAGetLastError(), "WSAPoll");
  const SOCKET accepted = ::accept(static_cast<SOCKET>(listener.value), nullptr, nullptr);
  if (accepted == INVALID_SOCKET) return classify(WSAGetLastError(), "accept");
  out.value = static_cast<std::intptr_t>(accepted);
  return make_status(NetError::kNone, std::string());
}

NetStatus net_local_port(SocketHandle handle, std::uint16_t& port) {
  sockaddr_in address;
  int length = static_cast<int>(sizeof(address));
  if (getsockname(static_cast<SOCKET>(handle.value), reinterpret_cast<sockaddr*>(&address), &length) ==
      SOCKET_ERROR) {
    return classify(WSAGetLastError(), "getsockname");
  }
  port = ntohs(address.sin_port);
  return make_status(NetError::kNone, std::string());
}

NetStatus net_wait_readable(SocketHandle handle, int timeout_millis, bool& readable) {
  readable = false;
  WSAPOLLFD entry;
  entry.fd = static_cast<SOCKET>(handle.value);
  entry.events = POLLIN;
  entry.revents = 0;
  const int ready = WSAPoll(&entry, 1, to_native_timeout(timeout_millis));
  if (ready == 0) return make_status(NetError::kTimeout, "wait_readable timed out");
  if (ready == SOCKET_ERROR) return classify(WSAGetLastError(), "WSAPoll");
  readable = true;
  return make_status(NetError::kNone, std::string());
}

NetStatus net_send_all(SocketHandle handle, std::string_view bytes) {
  std::size_t sent_total = 0;
  while (sent_total < bytes.size()) {
    const int chunk = static_cast<int>(std::min<std::size_t>(bytes.size() - sent_total, 65536));
    const int sent = ::send(static_cast<SOCKET>(handle.value), bytes.data() + sent_total, chunk, 0);
    if (sent == SOCKET_ERROR) {
      const int code = WSAGetLastError();
      if (code == WSAEINTR) continue;
      return classify(code, "send");
    }
    sent_total += static_cast<std::size_t>(sent);
  }
  return make_status(NetError::kNone, std::string());
}

NetStatus net_recv(SocketHandle handle, char* buffer, std::size_t capacity, std::size_t& received) {
  received = 0;
  const int chunk = static_cast<int>(std::min<std::size_t>(capacity, 65536));
  while (true) {
    const int count = ::recv(static_cast<SOCKET>(handle.value), buffer, chunk, 0);
    if (count == 0) return make_status(NetError::kPeerClosed, "peer closed the connection");
    if (count == SOCKET_ERROR) {
      const int code = WSAGetLastError();
      if (code == WSAEINTR) continue;
      return classify(code, "recv");
    }
    received = static_cast<std::size_t>(count);
    return make_status(NetError::kNone, std::string());
  }
}

void net_close(SocketHandle handle) {
  if (handle.value >= 0) closesocket(static_cast<SOCKET>(handle.value));
}

}  // namespace platform
}  // namespace cli
}  // namespace gda
