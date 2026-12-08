#pragma once

#include <string>
#include <string_view>

#include "platform/net.hpp"
#include "services/session/session.hpp"

namespace gda {
namespace cli {
namespace services {
namespace session {

class SocketChannel : public Channel {
 public:
  SocketChannel() = default;
  ~SocketChannel() override;

  SocketChannel(const SocketChannel&) = delete;
  SocketChannel& operator=(const SocketChannel&) = delete;

  bool connect(const Endpoint& endpoint, int timeout_millis, std::string& error);
  bool write_all(std::string_view bytes, std::string& error) override;
  bool read_some(std::string& out, int timeout_millis, bool& closed, std::string& error) override;
  void close() override;
  bool connected() const { return connected_; }

 private:
  gda::cli::platform::SocketHandle handle_ = gda::cli::platform::net_invalid_handle();
  bool connected_ = false;
};

}  // namespace session
}  // namespace services
}  // namespace cli
}  // namespace gda
