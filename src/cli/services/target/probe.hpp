#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "services/session/session.hpp"

namespace gda {
namespace cli {
namespace services {
namespace target {

enum class ProbeLevel { kLight, kStrict };

constexpr int kProbeTimeoutMillis = 800;
constexpr int kEndpointAliveTimeoutMillis = 300;
constexpr std::int64_t kEndpointAliveTtlMillis = 5000;

struct SocketPathIdentity {
  std::int64_t pid = 0;
  std::string suffix;
};

bool parse_socket_path_identity(std::string_view socket_path, SocketPathIdentity& out);
bool parse_probe_level(std::string_view text, ProbeLevel& out);
bool probe_tcp(std::string_view host, std::uint16_t port, int timeout_millis);

using ChannelFactory =
    std::function<std::unique_ptr<session::Channel>(const session::Endpoint&, int, std::string&)>;

bool probe_endpoint(const session::Endpoint& endpoint, ProbeLevel level, int timeout_millis);
bool probe_endpoint(const session::Endpoint& endpoint, ProbeLevel level, int timeout_millis,
                    const ChannelFactory& factory);

bool endpoint_alive(int port, int timeout_millis = kEndpointAliveTimeoutMillis);
bool cached_endpoint_alive(int port);
void prime_endpoint_alive(int port, bool alive);
void clear_endpoint_alive_cache();

}  // namespace target
}  // namespace services
}  // namespace cli
}  // namespace gda
