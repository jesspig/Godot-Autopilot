#include "services/target/probe.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "platform/net.hpp"
#include "platform/platform.hpp"
#include "services/session/socket_channel.hpp"

namespace gda {
namespace cli {
namespace services {
namespace target {
namespace {

struct AliveCacheEntry {
  int port = 0;
  bool alive = false;
  std::int64_t at = 0;
};

std::vector<AliveCacheEntry> g_alive_cache;

bool is_hex(char ch) {
  return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

bool is_digits(std::string_view text) {
  if (text.empty()) return false;
  for (const char ch : text) {
    if (ch < '0' || ch > '9') return false;
  }
  return true;
}

std::unique_ptr<session::Channel> default_channel(const session::Endpoint& endpoint, int timeout_millis,
                                                 std::string& error) {
  std::unique_ptr<session::SocketChannel> channel(new session::SocketChannel());
  if (!channel->connect(endpoint, timeout_millis, error)) return nullptr;
  return std::unique_ptr<session::Channel>(channel.release());
}

}  // namespace

bool parse_socket_path_identity(std::string_view socket_path, SocketPathIdentity& out) {
  out = SocketPathIdentity();
  std::size_t end = socket_path.size();
  const std::size_t slash = socket_path.find_last_of("/\\");
  const std::size_t begin = slash == std::string_view::npos ? 0 : slash + 1;
  std::string_view name = socket_path.substr(begin, end - begin);
  constexpr std::string_view kSuffix = ".sock";
  if (name.size() <= kSuffix.size()) return false;
  if (name.compare(name.size() - kSuffix.size(), kSuffix.size(), kSuffix) != 0) return false;
  name = name.substr(0, name.size() - kSuffix.size());
  std::vector<std::string_view> segments;
  std::size_t start = 0;
  while (start <= name.size()) {
    const std::size_t dash = name.find('-', start);
    segments.push_back(dash == std::string_view::npos ? name.substr(start) : name.substr(start, dash - start));
    if (dash == std::string_view::npos) break;
    start = dash + 1;
  }
  if (segments.size() < 4) return false;
  const std::string_view pid_text = segments[segments.size() - 2];
  const std::string_view suffix_text = segments.back();
  if (!is_digits(pid_text) || suffix_text.size() != 8) return false;
  for (const char ch : suffix_text) {
    if (!is_hex(ch)) return false;
  }
  const std::int64_t pid = std::stoll(std::string(pid_text));
  if (pid <= 0) return false;
  out.pid = pid;
  out.suffix = std::string(suffix_text);
  for (char& ch : out.suffix) {
    if (ch >= 'A' && ch <= 'F') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return true;
}

bool parse_probe_level(std::string_view text, ProbeLevel& out) {
  if (text.empty() || text == "light") {
    out = ProbeLevel::kLight;
    return true;
  }
  if (text == "strict") {
    out = ProbeLevel::kStrict;
    return true;
  }
  return false;
}

bool probe_tcp(std::string_view host, std::uint16_t port, int timeout_millis) {
  gda::cli::platform::net_startup();
  gda::cli::platform::SocketHandle handle = gda::cli::platform::net_invalid_handle();
  const gda::cli::platform::NetStatus status =
      gda::cli::platform::net_connect_tcp(host, port, timeout_millis, handle);
  if (!gda::cli::platform::net_ok(status)) return false;
  gda::cli::platform::net_close(handle);
  return true;
}

bool probe_endpoint(const session::Endpoint& endpoint, ProbeLevel level, int timeout_millis,
                    const ChannelFactory& factory) {
  std::string error;
  std::unique_ptr<session::Channel> channel = factory(endpoint, timeout_millis, error);
  if (channel == nullptr) return false;
  if (level == ProbeLevel::kLight) {
    channel->close();
    return true;
  }
  session::SessionLimits limits;
  limits.auth_timeout_millis = timeout_millis > 0 ? timeout_millis : kProbeTimeoutMillis;
  limits.request_timeout_millis = limits.auth_timeout_millis;
  session::Session session(*channel, endpoint, limits);
  session::SessionError session_error;
  const bool authenticated = session.authenticate(session_error);
  session.close();
  return authenticated;
}

bool probe_endpoint(const session::Endpoint& endpoint, ProbeLevel level, int timeout_millis) {
  return probe_endpoint(endpoint, level, timeout_millis, default_channel);
}

bool endpoint_alive(int port, int timeout_millis) {
  const std::int64_t now = gda::cli::platform::clock_now_millis();
  for (const AliveCacheEntry& entry : g_alive_cache) {
    if (entry.port != port) continue;
    if (now - entry.at < kEndpointAliveTtlMillis) return entry.alive;
  }
  const bool alive = port > 0 && port <= 65535 && probe_tcp("127.0.0.1", static_cast<std::uint16_t>(port),
                                                            timeout_millis);
  prime_endpoint_alive(port, alive);
  return alive;
}

bool cached_endpoint_alive(int port) {
  const std::int64_t now = gda::cli::platform::clock_now_millis();
  for (const AliveCacheEntry& entry : g_alive_cache) {
    if (entry.port != port) continue;
    if (now - entry.at < kEndpointAliveTtlMillis) return entry.alive;
  }
  return false;
}

void prime_endpoint_alive(int port, bool alive) {
  const std::int64_t now = gda::cli::platform::clock_now_millis();
  for (AliveCacheEntry& entry : g_alive_cache) {
    if (entry.port != port) continue;
    entry.alive = alive;
    entry.at = now;
    return;
  }
  AliveCacheEntry entry;
  entry.port = port;
  entry.alive = alive;
  entry.at = now;
  g_alive_cache.push_back(entry);
}

void clear_endpoint_alive_cache() { g_alive_cache.clear(); }

}  // namespace target
}  // namespace services
}  // namespace cli
}  // namespace gda
