#include "core/transport/ipc_transport.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <system_error>

#include "util/json_value.hpp"

#include "core/observability/log_system.hpp"
#include "core/protocol/gcp_envelope.hpp"
#include "core/transport/api_token.hpp"
#include "core/transport/ipc_framing.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <afunix.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace godot_autopilot {
namespace ipc_transport {

namespace {

#ifdef _WIN32
using native_socket = SOCKET;
using native_socket_len = int;

bool ensure_sockets(std::string &error) {
  static bool started = false;
  if (started) {
    return true;
  }
  WSADATA data;
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
    error = "WSAStartup failed";
    return false;
  }
  started = true;
  return true;
}

int last_socket_error() { return WSAGetLastError(); }

bool error_is_would_block(int code) {
  return code == WSAEWOULDBLOCK || code == WSAEINPROGRESS;
}

native_socket to_native(socket_handle handle) {
  return static_cast<native_socket>(handle);
}

void close_socket(socket_handle handle) {
  if (handle != kInvalidSocket) {
    closesocket(to_native(handle));
  }
}

bool set_nonblocking(socket_handle handle) {
  u_long mode = 1;
  return ioctlsocket(to_native(handle), FIONBIO, &mode) == 0;
}
#else
using native_socket = int;
using native_socket_len = socklen_t;

bool ensure_sockets(std::string &) { return true; }

int last_socket_error() { return errno; }

bool error_is_would_block(int code) {
  return code == EAGAIN || code == EWOULDBLOCK || code == EINPROGRESS;
}

native_socket to_native(socket_handle handle) { return handle; }

void close_socket(socket_handle handle) {
  if (handle != kInvalidSocket) {
    ::close(handle);
  }
}

bool set_nonblocking(socket_handle handle) {
  const int flags = fcntl(handle, F_GETFL, 0);
  if (flags < 0) {
    return false;
  }
  return fcntl(handle, F_SETFL, flags | O_NONBLOCK) >= 0;
}
#endif

bool fill_address(const std::string &socket_path, sockaddr_un &address,
                  std::string &error) {
  std::memset(&address, 0, sizeof(address));
  address.sun_family = AF_UNIX;
  if (socket_path.empty()) {
    error = "socket path is empty";
    return false;
  }
  if (socket_path.size() >= sizeof(address.sun_path)) {
    error = "socket path too long (" + std::to_string(socket_path.size()) +
            " >= " + std::to_string(sizeof(address.sun_path)) + ")";
    return false;
  }
  std::memcpy(address.sun_path, socket_path.c_str(), socket_path.size());
  address.sun_path[socket_path.size()] = '\0';
  return true;
}

bool fill_tcp_address(const std::string &host, int port, sockaddr_in &address,
                      std::string &error) {
  std::memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_port = htons(static_cast<std::uint16_t>(port));
  if (host.empty() || host == "127.0.0.1") {
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return true;
  }
  if (host == "::1" || host == "localhost") {
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return true;
  }
  error = "IPC TCP listen only accepts loopback hosts";
  return false;
}

std::string json_escape(const std::string &text) {
  std::string out;
  for (char c : text) {
    if (c == '"' || c == '\\') {
      out.push_back('\\');
      out.push_back(c);
    } else if (c == '\n') {
      out += "\\n";
    } else if (c == '\r') {
      out += "\\r";
    } else if (c == '\t') {
      out += "\\t";
    } else {
      out.push_back(c);
    }
  }
  return out;
}

std::string auth_response_frame(const std::string &id, bool ok,
                               int code, const std::string &message) {
  std::string out = "{\"v\":1,\"kind\":\"auth_response\",\"id\":\"";
  out += json_escape(id);
  out += "\",\"request_id\":\"";
  out += json_escape(id);
  out += "\",\"status\":\"";
  out += ok ? "ok" : "error";
  out += "\",\"error\":";
  out += std::to_string(code);
  out += ",\"error_message\":\"";
  out += json_escape(message);
  out += "\"}";
  return out;
}

bool extract_token_value(const std::string &frame, std::string &out) {
  constexpr const char *key = "gda_token";
  constexpr std::size_t key_length = 9;
  std::size_t position = frame.find(key);
  while (position != std::string::npos) {
    const bool preceded_by_quote =
        position > 0 && frame[position - 1] == '"';
    const std::size_t after = position + key_length;
    const bool followed_by_quote = after < frame.size() && frame[after] == '"';
    if (preceded_by_quote && followed_by_quote) {
      const std::size_t colon = frame.find(':', after);
      if (colon != std::string::npos && colon - after <= 4) {
        bool only_space = true;
        for (std::size_t i = after + 1; i < colon; ++i) {
          if (frame[i] != ' ' && frame[i] != '\t') {
            only_space = false;
            break;
          }
        }
        if (only_space && colon + 1 < frame.size() &&
            frame[colon + 1] == '"') {
          std::size_t value_end = colon + 2;
          bool escaped = false;
          while (value_end < frame.size()) {
            if (!escaped && frame[value_end] == '"') {
              break;
            }
            escaped = !escaped && frame[value_end] == '\\';
            if (frame[value_end] != '\\') {
              escaped = false;
            }
            ++value_end;
          }
          if (value_end < frame.size()) {
            out = frame.substr(colon + 2, value_end - colon - 2);
            return true;
          }
        }
      }
    }
    position = frame.find(key, position + 1);
  }
  return false;
}

bool parse_unsigned_limit(const char *name, std::size_t fallback,
                          std::size_t min_value, std::size_t max_value,
                          std::size_t &out, std::string &error) {
  const char *raw = std::getenv(name);
  if (raw == nullptr || *raw == '\0') {
    out = fallback;
    return true;
  }
  std::size_t value = 0;
  for (const char *p = raw; *p != '\0'; ++p) {
    if (*p < '0' || *p > '9') {
      error = std::string(name) + " must be a decimal count";
      return false;
    }
    const std::size_t digit = static_cast<std::size_t>(*p - '0');
    if (value > (std::numeric_limits<std::size_t>::max() - digit) / 10) {
      error = std::string(name) + " is out of range";
      return false;
    }
    value = value * 10 + digit;
  }
  if (value < min_value || value > max_value) {
    error = std::string(name) + " must be between " +
            std::to_string(min_value) + " and " + std::to_string(max_value);
    return false;
  }
  out = value;
  return true;
}

std::size_t g_unauthenticated_connections = kMaxUnauthenticatedConnections;
std::chrono::milliseconds g_handshake_timeout = kIpcHandshakeTimeout;
std::size_t g_auth_failure_attempts = kMaxAuthFailuresPerConnection;
std::chrono::milliseconds g_auth_failure_backoff = kAuthFailureBackoff;

bool is_admission_active(ConnectionState state) {
  return state == ConnectionState::kAccepted ||
         state == ConnectionState::kHandshaking;
}

bool is_unauthenticated_state(ConnectionState state) {
  return state == ConnectionState::kAccepted ||
         state == ConnectionState::kHandshaking ||
         state == ConnectionState::kClosing;
}

} // namespace

bool load_admission_limits(std::size_t unauthenticated_connections,
                           std::chrono::milliseconds handshake_timeout,
                           std::size_t auth_failure_attempts,
                           std::chrono::milliseconds auth_failure_backoff,
                           std::string &error) {
  constexpr std::size_t kMinConnections = 1;
  constexpr std::size_t kMaxConnections = kMaxIpcConnections;
  constexpr long long kMinMilliseconds = 100;
  constexpr long long kMaxMilliseconds = 60000;
  if (unauthenticated_connections < kMinConnections ||
      unauthenticated_connections > kMaxConnections ||
      handshake_timeout.count() < kMinMilliseconds ||
      handshake_timeout.count() > kMaxMilliseconds ||
      auth_failure_attempts < kMinConnections ||
      auth_failure_attempts > 10 ||
      auth_failure_backoff.count() < kMinMilliseconds ||
      auth_failure_backoff.count() > kMaxMilliseconds) {
    error = "IPC admission limits are out of range";
    return false;
  }
  std::size_t resolved_connections = unauthenticated_connections;
  std::size_t resolved_attempts = auth_failure_attempts;
  std::size_t resolved_handshake_ms =
      static_cast<std::size_t>(handshake_timeout.count());
  std::size_t resolved_backoff_ms =
      static_cast<std::size_t>(auth_failure_backoff.count());
  if (!parse_unsigned_limit("GDA_IPC_UNAUTH_CONNECTIONS",
                            unauthenticated_connections, kMinConnections,
                            kMaxConnections, resolved_connections, error)) {
    return false;
  }
  if (!parse_unsigned_limit("GDA_IPC_HANDSHAKE_TIMEOUT_MS",
                            resolved_handshake_ms,
                            static_cast<std::size_t>(kMinMilliseconds),
                            static_cast<std::size_t>(kMaxMilliseconds),
                            resolved_handshake_ms, error)) {
    return false;
  }
  if (!parse_unsigned_limit("GDA_IPC_AUTH_FAILURE_ATTEMPTS",
                            auth_failure_attempts, kMinConnections, 10,
                            resolved_attempts, error)) {
    return false;
  }
  if (!parse_unsigned_limit("GDA_IPC_AUTH_FAILURE_BACKOFF_MS",
                            resolved_backoff_ms,
                            static_cast<std::size_t>(kMinMilliseconds),
                            static_cast<std::size_t>(kMaxMilliseconds),
                            resolved_backoff_ms, error)) {
    return false;
  }
  g_unauthenticated_connections = resolved_connections;
  g_handshake_timeout = std::chrono::milliseconds(
      static_cast<std::chrono::milliseconds::rep>(resolved_handshake_ms));
  g_auth_failure_attempts = resolved_attempts;
  g_auth_failure_backoff = std::chrono::milliseconds(
      static_cast<std::chrono::milliseconds::rep>(resolved_backoff_ms));
  return true;
}

std::size_t max_unauthenticated_connections() {
  return g_unauthenticated_connections;
}

std::chrono::milliseconds handshake_timeout() { return g_handshake_timeout; }

std::size_t max_auth_failure_attempts() { return g_auth_failure_attempts; }

std::chrono::milliseconds auth_failure_backoff() {
  return g_auth_failure_backoff;
}

IpcTransport::~IpcTransport() { stop(); }

bool IpcTransport::is_listening() const {
  return listen_handle_ != kInvalidSocket;
}

const std::string &IpcTransport::bound_path() const { return bound_path_; }

std::uint64_t IpcTransport::bound_dev() const { return bound_dev_; }

std::uint64_t IpcTransport::bound_ino() const { return bound_ino_; }

const std::string &IpcTransport::kind() const { return kind_; }

const std::string &IpcTransport::host() const { return host_; }

int IpcTransport::port() const { return bound_port_; }

bool IpcTransport::acquire_in_flight() {
  std::size_t current = in_flight_.load(std::memory_order_relaxed);
  while (current < kMaxIpcInFlight) {
    if (in_flight_.compare_exchange_weak(current, current + 1,
                                         std::memory_order_acq_rel)) {
      return true;
    }
  }
  return false;
}

void IpcTransport::release_in_flight() {
  in_flight_.fetch_sub(1, std::memory_order_acq_rel);
}

std::size_t IpcTransport::connection_count() const {
  return connections_.size();
}

const IpcConnectionStats &IpcTransport::stats() const { return stats_; }

void IpcTransport::note_parse_attempt() { ++stats_.parse_attempts; }

IpcTransport &IpcTransport::parse_counter() { return ipc_transport_instance(); }

bool IpcTransport::listen(const std::string &socket_path, std::string &error) {
  const std::string generated = api_token::generate_token();
  if (generated.empty()) {
    error = "IPC token generation failed; refusing to listen";
    return false;
  }
  return listen_unix(socket_path, generated, error);
}

bool IpcTransport::listen_unix(const std::string &socket_path,
                               const std::string &token, std::string &error) {
  if (is_listening()) {
    error = "ipc transport is already listening";
    return false;
  }
  if (!ensure_sockets(error)) {
    return false;
  }
  if (token.empty()) {
    error = "IPC token is empty; refusing to listen";
    return false;
  }
  sockaddr_un address;
  if (!fill_address(socket_path, address, error)) {
    return false;
  }
  const socket_handle handle =
      static_cast<socket_handle>(::socket(AF_UNIX, SOCK_STREAM, 0));
  if (handle == kInvalidSocket) {
    error = "socket() failed (" + std::to_string(last_socket_error()) + ")";
    return false;
  }
  if (!set_nonblocking(handle)) {
    close_socket(handle);
    error = "failed to switch the socket to non-blocking mode";
    return false;
  }
  if (::bind(to_native(handle), reinterpret_cast<sockaddr *>(&address),
             static_cast<native_socket_len>(sizeof(address))) != 0) {
    close_socket(handle);
    error = "bind() failed (" + std::to_string(last_socket_error()) + ")";
    return false;
  }
  if (::listen(to_native(handle), SOMAXCONN) != 0) {
    close_socket(handle);
    error = "listen() failed (" + std::to_string(last_socket_error()) + ")";
    return false;
  }
#ifndef _WIN32
  struct stat bound_stat{};
  if (::stat(socket_path.c_str(), &bound_stat) != 0) {
    close_socket(handle);
    error = "stat() failed for the bound socket (" +
            std::to_string(last_socket_error()) + ")";
    return false;
  }
  bound_dev_ = static_cast<std::uint64_t>(bound_stat.st_dev);
  bound_ino_ = static_cast<std::uint64_t>(bound_stat.st_ino);
#else
  bound_dev_ = 0;
  bound_ino_ = 0;
#endif
  listen_handle_ = handle;
  bound_path_ = socket_path;
  kind_ = "unix";
  host_.clear();
  bound_port_ = 0;
  token_ = token;
  return true;
}

bool IpcTransport::listen_tcp(const std::string &host, int requested_port,
                              const std::string &token, std::string &error) {
  if (is_listening()) {
    error = "ipc transport is already listening";
    return false;
  }
  if (!ensure_sockets(error)) {
    return false;
  }
  if (token.empty()) {
    error = "IPC token is empty; refusing to listen";
    return false;
  }
  sockaddr_in address;
  if (!fill_tcp_address(host, requested_port, address, error)) {
    return false;
  }
  const socket_handle handle =
      static_cast<socket_handle>(::socket(AF_INET, SOCK_STREAM, 0));
  if (handle == kInvalidSocket) {
    error = "socket() failed (" + std::to_string(last_socket_error()) + ")";
    return false;
  }
#ifdef _WIN32
  int exclusive = 1;
  if (::setsockopt(to_native(handle), SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                   reinterpret_cast<const char *>(&exclusive),
                   sizeof(exclusive)) != 0) {
    close_socket(handle);
    error = "failed to enable exclusive IPC TCP binding (" +
            std::to_string(last_socket_error()) + ")";
    return false;
  }
#endif
  if (!set_nonblocking(handle)) {
    close_socket(handle);
    error = "failed to switch the socket to non-blocking mode";
    return false;
  }
  if (::bind(to_native(handle), reinterpret_cast<sockaddr *>(&address),
             static_cast<native_socket_len>(sizeof(address))) != 0) {
    close_socket(handle);
    error = "bind() failed (" + std::to_string(last_socket_error()) + ")";
    return false;
  }
  if (::listen(to_native(handle), SOMAXCONN) != 0) {
    close_socket(handle);
    error = "listen() failed (" + std::to_string(last_socket_error()) + ")";
    return false;
  }
  sockaddr_in bound{};
  native_socket_len bound_len = static_cast<native_socket_len>(sizeof(bound));
  if (getsockname(to_native(handle), reinterpret_cast<sockaddr *>(&bound),
                  &bound_len) != 0) {
    close_socket(handle);
    error = "getsockname() failed (" + std::to_string(last_socket_error()) +
            ")";
    return false;
  }
  listen_handle_ = handle;
  bound_path_.clear();
  bound_dev_ = 0;
  bound_ino_ = 0;
  kind_ = "tcp";
  host_ = "127.0.0.1";
  bound_port_ = ntohs(bound.sin_port);
  token_ = token;
  return true;
}

void IpcTransport::stop() {
  close_all();
  if (listen_handle_ != kInvalidSocket) {
    close_socket(listen_handle_);
    listen_handle_ = kInvalidSocket;
  }
#ifndef _WIN32
  if (!bound_path_.empty() && bound_dev_ != 0 && bound_ino_ != 0) {
    struct stat current{};
    if (::stat(bound_path_.c_str(), &current) == 0 &&
        static_cast<std::uint64_t>(current.st_dev) == bound_dev_ &&
        static_cast<std::uint64_t>(current.st_ino) == bound_ino_) {
      std::error_code ec;
      std::filesystem::remove(bound_path_, ec);
    }
  }
#endif
  bound_path_.clear();
  bound_dev_ = 0;
  bound_ino_ = 0;
  kind_.clear();
  host_.clear();
  bound_port_ = 0;
  token_.clear();
  line_handler_ = {};
  {
    std::lock_guard<std::mutex> lock(outbox_mutex_);
    outbox_.clear();
  }
}

void IpcTransport::pump() {
  if (!is_listening()) {
    return;
  }
  accept_pending();
  drain_outbox();
  service_connections();
  drain_outbox();
  flush_writes();
}

void IpcTransport::set_line_handler(LineHandler handler) {
  line_handler_ = std::move(handler);
}

void IpcTransport::set_connection_close_handler(ConnectionCloseHandler handler) {
  close_handler_ = std::move(handler);
}

void IpcTransport::queue_line(std::uint64_t connection_id, std::string text) {
  if (text.empty()) {
    return;
  }
  std::string frame = ipc_framing::encode_length_prefixed(text);
  std::lock_guard<std::mutex> lock(outbox_mutex_);
  std::size_t queued = 0;
  for (const auto &entry : outbox_) {
    queued += entry.second.size();
  }
  if (queued > kMaxIpcOutboxBytes ||
      frame.size() > kMaxIpcOutboxBytes - queued) {
    LogSystem::instance().log(
        LogLevel::Warning, LogCategory::Transport,
        "IPC outbox reached the " +
            std::to_string(kMaxIpcOutboxBytes) +
            " byte limit; dropping a " + std::to_string(frame.size()) +
            " byte frame for connection " + std::to_string(connection_id));
    return;
  }
  outbox_.emplace_back(connection_id, std::move(frame));
}

bool IpcTransport::parse_auth_frame(const std::string &frame, std::string &id,
                                    std::string &token) {
  std::size_t cursor = frame.find("\"kind\"");
  if (cursor == std::string::npos) {
    return false;
  }
  cursor = frame.find(':', cursor);
  if (cursor == std::string::npos) {
    return false;
  }
  std::size_t begin = cursor + 1;
  while (begin < frame.size() && (frame[begin] == ' ' || frame[begin] == '\t')) {
    ++begin;
  }
  if (begin >= frame.size() || frame[begin] != '"') {
    return false;
  }
  ++begin;
  const std::size_t end = frame.find('"', begin);
  if (end == std::string::npos ||
      frame.substr(begin, end - begin) != "auth") {
    return false;
  }
  std::size_t id_cursor = frame.find("\"id\"");
  if (id_cursor == std::string::npos) {
    return false;
  }
  id_cursor = frame.find(':', id_cursor);
  if (id_cursor == std::string::npos) {
    return false;
  }
  std::size_t id_begin = id_cursor + 1;
  while (id_begin < frame.size() &&
         (frame[id_begin] == ' ' || frame[id_begin] == '\t')) {
    ++id_begin;
  }
  if (id_begin >= frame.size() || frame[id_begin] != '"') {
    return false;
  }
  ++id_begin;
  const std::size_t id_end = frame.find('"', id_begin);
  if (id_end == std::string::npos) {
    return false;
  }
  id = frame.substr(id_begin, id_end - id_begin);
  if (id.empty() || id.size() > gda::gcp::kMaxIdLength) {
    return false;
  }
  return extract_token_value(frame, token);
}

bool IpcTransport::authenticate(std::uint64_t connection_id,
                                const std::string &frame) {
  std::string id;
  std::string presented;
  if (frame.empty() || frame.front() != '{' || frame.back() != '}') {
    queue_line(connection_id, auth_response_frame("", false, 7,
                                                  "auth frame is not a JSON object"));
    return false;
  }
  if (frame.size() > ipc_framing::max_frame_bytes(false)) {
    ++stats_.unauthenticated_rejected;
    queue_line(connection_id, auth_response_frame("", false, 7,
                                                  "auth frame exceeds limit"));
    return false;
  }
  if (!parse_auth_frame(frame, id, presented)) {
    queue_line(connection_id, auth_response_frame("", false, 7,
                                                  "kind=auth frame with id and gda_token is required"));
    return false;
  }
  if (token_.empty()) {
    queue_line(connection_id,
               auth_response_frame(id, false, 7, "IPC token unavailable"));
    return false;
  }
  if (presented.empty() ||
      !api_token::constant_time_equals(token_, presented)) {
    queue_line(connection_id,
               auth_response_frame(id, false, 7, "IPC token rejected"));
    return false;
  }
  queue_line(connection_id, auth_response_frame(id, true, 0, "authenticated"));
  return true;
}

void IpcTransport::drain_outbox() {
  std::vector<std::pair<std::uint64_t, std::string>> pending;
  {
    std::lock_guard<std::mutex> lock(outbox_mutex_);
    pending.swap(outbox_);
  }
  for (auto &entry : pending) {
    for (Connection &connection : connections_) {
      if (connection.id != entry.first) {
        continue;
      }
      if (connection.handle == kInvalidSocket) {
        break;
      }
      if (entry.second.size() > kMaxIpcWriteBufferBytes ||
          connection.write_buffer.size() >
              kMaxIpcWriteBufferBytes - entry.second.size()) {
        LogSystem::instance().log(
            LogLevel::Warning, LogCategory::Transport,
            "IPC connection " + std::to_string(connection.id) +
                " reached the " + std::to_string(kMaxIpcWriteBufferBytes) +
                " byte write buffer limit; closing the connection");
        close_connection(connection);
        break;
      }
      connection.write_buffer += entry.second;
      break;
    }
  }
}

void IpcTransport::accept_pending() {
  std::size_t accepted = 0;
  std::size_t unauthenticated = 0;
  for (const Connection &connection : connections_) {
    if (is_unauthenticated_state(connection.state)) {
      ++unauthenticated;
    }
  }
  while (accepted < kMaxIpcAcceptsPerFrame &&
         connections_.size() < kMaxIpcConnections) {
    sockaddr_storage peer;
    native_socket_len peer_len = static_cast<native_socket_len>(sizeof(peer));
    const socket_handle handle = static_cast<socket_handle>(::accept(
        to_native(listen_handle_), reinterpret_cast<sockaddr *>(&peer),
        &peer_len));
    if (handle == kInvalidSocket) {
      return;
    }
    if (unauthenticated >= max_unauthenticated_connections()) {
      close_socket(handle);
      ++stats_.unauthenticated_rejected;
      ++accepted;
      continue;
    }
    if (!set_nonblocking(handle)) {
      close_socket(handle);
      ++accepted;
      continue;
    }
    Connection connection;
    connection.handle = handle;
    connection.id = next_connection_id_++;
    connection.state = ConnectionState::kAccepted;
    connection.handshake_start = std::chrono::steady_clock::now();
    connection.last_activity = connection.handshake_start;
    connections_.push_back(std::move(connection));
    ++unauthenticated;
    stats_.accepted += 1;
    ++accepted;
  }
}

void IpcTransport::service_connections() {
  const auto now = std::chrono::steady_clock::now();
  for (Connection &connection : connections_) {
    if (connection.handle == kInvalidSocket) {
      continue;
    }
    if (connection.state == ConnectionState::kClosing) {
      if (connection.write_buffer.empty()) {
        close_connection(connection);
      }
      continue;
    }
    if (is_admission_active(connection.state) &&
        now - connection.handshake_start >= handshake_timeout()) {
      ++stats_.unauthenticated_rejected;
      close_connection(connection);
      continue;
    }
    if (connection.state == ConnectionState::kHandshaking &&
        now < connection.auth_retry_at) {
      continue;
    }
    if (now - connection.last_activity > kIpcIdleTimeout) {
      close_connection(connection);
      continue;
    }
    char buffer[4096];
    std::size_t read_budget = kMaxIpcReadPerConnectionPerFrame;
    bool closed = false;
    while (read_budget > 0 && !closed) {
      const std::size_t want =
          std::min<std::size_t>(sizeof(buffer), read_budget);
      const int got = ::recv(to_native(connection.handle), buffer,
                             static_cast<int>(want), 0);
      if (got > 0) {
        const std::size_t room = kMaxIpcConnectionBuffer > connection.buffer.size()
                                     ? kMaxIpcConnectionBuffer - connection.buffer.size()
                                     : 0;
        connection.buffer.append(
            buffer, std::min<std::size_t>(static_cast<std::size_t>(got), room));
        connection.last_activity = now;
        stats_.bytes_read += static_cast<std::uint64_t>(got);
        read_budget -= static_cast<std::size_t>(got);
        continue;
      }
      if (got == 0) {
        closed = true;
        break;
      }
      const int code = last_socket_error();
      if (!error_is_would_block(code)) {
        closed = true;
      }
      break;
    }
    if (closed) {
      close_connection(connection);
      continue;
    }
    const bool authenticated =
        connection.state == ConnectionState::kAuthenticated;
    const std::size_t limit = ipc_framing::max_frame_bytes(authenticated);
    const ipc_framing::ExtractedFrames frames =
        ipc_framing::extract_length_prefixed(connection.buffer, limit);
    connection.buffer = frames.remainder;
    if (frames.overflow) {
      if (!authenticated) {
        ++stats_.unauthenticated_rejected;
      }
      close_connection(connection);
      continue;
    }
    for (const std::string &frame : frames.frames) {
      if (!authenticated) {
        connection.state = ConnectionState::kHandshaking;
        if (!authenticate(connection.id, frame)) {
          ++connection.auth_failures;
          ++stats_.unauthenticated_rejected;
          if (connection.auth_failures >= max_auth_failure_attempts()) {
            connection.state = ConnectionState::kClosing;
            connection.close_after_flush = true;
          } else {
            connection.auth_retry_at =
                now + auth_failure_backoff();
          }
          break;
        }
        connection.state = ConnectionState::kAuthenticated;
        continue;
      }
      if (line_handler_) {
        note_parse_attempt();
        line_handler_(connection.id, frame);
      }
    }
  }
  const std::size_t before = connections_.size();
  connections_.erase(
      std::remove_if(connections_.begin(), connections_.end(),
                     [](const Connection &connection) {
                       return connection.handle == kInvalidSocket;
                     }),
      connections_.end());
  if (before > connections_.size()) {
    stats_.closed += static_cast<std::uint64_t>(before - connections_.size());
  }
}

void IpcTransport::flush_writes() {
  for (Connection &connection : connections_) {
    if (connection.handle == kInvalidSocket) {
      continue;
    }
    std::size_t budget = 65536;
    while (!connection.write_buffer.empty() && budget > 0) {
      const std::size_t want =
          std::min<std::size_t>(connection.write_buffer.size(), budget);
      const int sent = ::send(to_native(connection.handle),
                              connection.write_buffer.data(),
                              static_cast<int>(want), 0);
      if (sent <= 0) {
        const int code = last_socket_error();
        if (!error_is_would_block(code)) {
          close_connection(connection);
        }
        break;
      }
      connection.write_buffer.erase(0, static_cast<std::size_t>(sent));
      budget -= static_cast<std::size_t>(sent);
    }
    if (connection.close_after_flush && connection.write_buffer.empty()) {
      close_connection(connection);
    }
  }
}

void IpcTransport::close_connection(Connection &connection) {
  const bool was_open = connection.handle != kInvalidSocket;
  const std::uint64_t connection_id = connection.id;
  close_socket(connection.handle);
  connection.handle = kInvalidSocket;
  connection.write_buffer.clear();
  connection.write_buffer.shrink_to_fit();
  if (was_open && close_handler_) {
    close_handler_(connection_id);
  }
}

void IpcTransport::close_all() {
  for (Connection &connection : connections_) {
    close_connection(connection);
  }
  connections_.clear();
}

IpcTransport &ipc_transport_instance() {
  static IpcTransport transport;
  return transport;
}

} // namespace ipc_transport
} // namespace godot_autopilot