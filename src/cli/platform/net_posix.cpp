#include "platform/net.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <chrono>
#include <string>
#include <string_view>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

namespace gda {
namespace cli {
namespace platform {
namespace {

NetStatus make_status(NetError error, std::string message) {
  NetStatus status;
  status.error = error;
  status.message = std::move(message);
  return status;
}

NetStatus classify(int code, std::string_view context) {
  const std::string message = std::string(context) + ": " + std::strerror(code);
  if (code == ECONNREFUSED) return make_status(NetError::kConnectionRefused, message);
  if (code == ETIMEDOUT) return make_status(NetError::kTimeout, message);
  if (code == ECONNRESET || code == EPIPE || code == ENOTCONN || code == ECONNABORTED) {
    return make_status(NetError::kPeerClosed, message);
  }
  return make_status(NetError::kOther, message);
}

bool set_non_blocking(int handle, bool enabled) {
  const int flags = fcntl(handle, F_GETFL, 0);
  if (flags < 0) return false;
  const int updated = enabled ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
  return fcntl(handle, F_SETFL, updated) == 0;
}

NetStatus wait_for(std::intptr_t handle, short events, int timeout_millis, bool& ready) {
  ready = false;
  struct pollfd entry;
  entry.fd = static_cast<int>(handle);
  entry.events = events;
  entry.revents = 0;
  while (true) {
    const int result = ::poll(&entry, 1, timeout_millis);
    if (result < 0) {
      if (errno == EINTR) continue;
      return classify(errno, "poll");
    }
    if (result == 0) return make_status(NetError::kTimeout, "poll timed out");
    ready = true;
    return make_status(NetError::kNone, std::string());
  }
}

NetStatus connect_socket(int handle, const sockaddr* address, socklen_t length, int timeout_millis,
                         SocketHandle& out) {
  if (!set_non_blocking(handle, true)) {
    const NetStatus failure = classify(errno, "fcntl");
    ::close(handle);
    return failure;
  }
  const auto connect_start = std::chrono::steady_clock::now();
  const int result = ::connect(handle, address, length);
  if (result != 0) {
    const int code = errno;
    if (code != EINPROGRESS && code != EWOULDBLOCK) {
      ::close(handle);
      return classify(code, "connect");
    }
    const auto spent = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - connect_start)
                           .count();
    const int remaining = timeout_millis - static_cast<int>(spent);
    bool writable = false;
    const NetStatus waited = wait_for(handle, POLLOUT, remaining > 0 ? remaining : 0, writable);
    if (!net_ok(waited)) {
      ::close(handle);
      return waited;
    }
    int detail = 0;
    socklen_t detail_length = sizeof(detail);
    if (getsockopt(handle, SOL_SOCKET, SO_ERROR, &detail, &detail_length) != 0) {
      const NetStatus failure = classify(errno, "getsockopt");
      ::close(handle);
      return failure;
    }
    if (detail != 0) {
      ::close(handle);
      return classify(detail, "connect");
    }
  }
  set_non_blocking(handle, false);
  out.value = static_cast<std::intptr_t>(handle);
  return make_status(NetError::kNone, std::string());
}

}  // namespace

bool net_ok(const NetStatus& status) { return status.error == NetError::kNone; }

SocketHandle net_invalid_handle() { return SocketHandle{-1}; }

void net_startup() {}

void net_shutdown() {}

NetStatus net_connect_tcp(std::string_view host, std::uint16_t port, int timeout_millis, SocketHandle& out) {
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
    const int handle = ::socket(entry->ai_family, entry->ai_socktype, entry->ai_protocol);
    if (handle < 0) {
      last = classify(errno, "socket");
      continue;
    }
    last = connect_socket(handle, entry->ai_addr, entry->ai_addrlen, timeout_millis, out);
    if (net_ok(last)) break;
  }
  freeaddrinfo(results);
  return last;
}

NetStatus net_connect_unix(std::string_view path, int timeout_millis, SocketHandle& out) {
  const int handle = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (handle < 0) return classify(errno, "socket");
  sockaddr_un address;
  std::memset(&address, 0, sizeof(address));
  address.sun_family = AF_UNIX;
  if (path.size() >= sizeof(address.sun_path)) {
    ::close(handle);
    return make_status(NetError::kUnsupported, "unix socket path is too long");
  }
  std::memcpy(address.sun_path, path.data(), path.size());
  return connect_socket(handle, reinterpret_cast<sockaddr*>(&address), sizeof(address), timeout_millis, out);
}

NetStatus net_connect_pipe(std::string_view name, int timeout_millis, SocketHandle& out) {
  (void)name;
  (void)timeout_millis;
  (void)out;
  return make_status(NetError::kUnsupported, "named pipe endpoints are not used by the native control plane");
}

NetStatus net_listen_loopback(std::uint16_t& port, SocketHandle& listener) {
  const int handle = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (handle < 0) return classify(errno, "socket");
  int reuse = 1;
  setsockopt(handle, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
  sockaddr_in address;
  std::memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = 0;
  if (::bind(handle, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
    const NetStatus failure = classify(errno, "bind");
    ::close(handle);
    return failure;
  }
  if (::listen(handle, 8) != 0) {
    const NetStatus failure = classify(errno, "listen");
    ::close(handle);
    return failure;
  }
  socklen_t length = sizeof(address);
  if (getsockname(handle, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
    const NetStatus failure = classify(errno, "getsockname");
    ::close(handle);
    return failure;
  }
  port = ntohs(address.sin_port);
  listener.value = static_cast<std::intptr_t>(handle);
  return make_status(NetError::kNone, std::string());
}

NetStatus net_accept(SocketHandle listener, int timeout_millis, SocketHandle& out) {
  bool ready = false;
  const NetStatus waited =
      wait_for(listener.value, POLLIN, timeout_millis, ready);
  if (!net_ok(waited)) return waited;
  const int accepted = ::accept(static_cast<int>(listener.value), nullptr, nullptr);
  if (accepted < 0) return classify(errno, "accept");
  out.value = static_cast<std::intptr_t>(accepted);
  return make_status(NetError::kNone, std::string());
}

NetStatus net_local_port(SocketHandle handle, std::uint16_t& port) {
  sockaddr_in address;
  socklen_t length = sizeof(address);
  if (getsockname(static_cast<int>(handle.value), reinterpret_cast<sockaddr*>(&address), &length) != 0) {
    return classify(errno, "getsockname");
  }
  port = ntohs(address.sin_port);
  return make_status(NetError::kNone, std::string());
}

NetStatus net_wait_readable(SocketHandle handle, int timeout_millis, bool& readable) {
  return wait_for(handle.value, POLLIN, timeout_millis, readable);
}

NetStatus net_send_all(SocketHandle handle, std::string_view bytes) {
  std::size_t sent_total = 0;
  while (sent_total < bytes.size()) {
    const ssize_t sent =
        ::send(static_cast<int>(handle.value), bytes.data() + sent_total, bytes.size() - sent_total, MSG_NOSIGNAL);
    if (sent < 0) {
      if (errno == EINTR) continue;
      return classify(errno, "send");
    }
    sent_total += static_cast<std::size_t>(sent);
  }
  return make_status(NetError::kNone, std::string());
}

NetStatus net_recv(SocketHandle handle, char* buffer, std::size_t capacity, std::size_t& received) {
  received = 0;
  while (true) {
    const ssize_t count = ::recv(static_cast<int>(handle.value), buffer, capacity, 0);
    if (count == 0) return make_status(NetError::kPeerClosed, "peer closed the connection");
    if (count < 0) {
      const int code = errno;
      if (code == EINTR) continue;
      if (code == EAGAIN || code == EWOULDBLOCK) {
        return make_status(NetError::kTimeout, "recv would block");
      }
      return classify(code, "recv");
    }
    received = static_cast<std::size_t>(count);
    return make_status(NetError::kNone, std::string());
  }
}

void net_close(SocketHandle handle) {
  if (handle.value >= 0) ::close(static_cast<int>(handle.value));
}

}  // namespace platform
}  // namespace cli
}  // namespace gda
