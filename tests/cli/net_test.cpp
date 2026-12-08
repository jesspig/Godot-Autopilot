#include <gtest/gtest.h>

#include <cstdint>
#include <string>

#include "platform/net.hpp"

namespace {

using namespace gda::cli::platform;

}  // namespace

TEST(NetPrimitives, LoopbackRoundTripAndPeerClose) {
  net_startup();
  std::uint16_t port = 0;
  SocketHandle listener = net_invalid_handle();
  ASSERT_TRUE(net_ok(net_listen_loopback(port, listener))) << "cannot bind loopback";
  ASSERT_GT(port, 0);

  SocketHandle client = net_invalid_handle();
  ASSERT_TRUE(net_ok(net_connect_tcp("127.0.0.1", port, 2000, client)));

  SocketHandle server = net_invalid_handle();
  ASSERT_TRUE(net_ok(net_accept(listener, 2000, server)));

  const std::string payload = "hello-ipc";
  ASSERT_TRUE(net_ok(net_send_all(client, payload)));

  bool readable = false;
  ASSERT_TRUE(net_ok(net_wait_readable(server, 2000, readable)));
  EXPECT_TRUE(readable);

  char buffer[64];
  std::size_t received = 0;
  ASSERT_TRUE(net_ok(net_recv(server, buffer, sizeof(buffer), received)));
  EXPECT_EQ(std::string(buffer, received), payload);

  net_close(client);
  const NetStatus closed = net_recv(server, buffer, sizeof(buffer), received);
  EXPECT_EQ(closed.error, NetError::kPeerClosed);

  net_close(server);
  net_close(listener);
  net_shutdown();
}

TEST(NetPrimitives, WaitReadableTimesOut) {
  net_startup();
  std::uint16_t port = 0;
  SocketHandle listener = net_invalid_handle();
  ASSERT_TRUE(net_ok(net_listen_loopback(port, listener)));
  SocketHandle client = net_invalid_handle();
  ASSERT_TRUE(net_ok(net_connect_tcp("127.0.0.1", port, 2000, client)));
  SocketHandle server = net_invalid_handle();
  ASSERT_TRUE(net_ok(net_accept(listener, 2000, server)));

  bool readable = true;
  const NetStatus status = net_wait_readable(server, 50, readable);
  EXPECT_EQ(status.error, NetError::kTimeout);
  EXPECT_FALSE(readable);

  net_close(client);
  net_close(server);
  net_close(listener);
  net_shutdown();
}

TEST(NetPrimitives, ConnectionRefusedIsClassified) {
  net_startup();
  std::uint16_t port = 0;
  SocketHandle listener = net_invalid_handle();
  ASSERT_TRUE(net_ok(net_listen_loopback(port, listener)));
  net_close(listener);

  SocketHandle client = net_invalid_handle();
  const NetStatus status = net_connect_tcp("127.0.0.1", port, 10000, client);
  EXPECT_EQ(status.error, NetError::kConnectionRefused) << status.message;
  net_close(client);
  net_shutdown();
}

TEST(NetPrimitives, PipeEndpointIsExplicitlyUnsupported) {
  SocketHandle handle = net_invalid_handle();
  const NetStatus status = net_connect_pipe("gda-test", 100, handle);
  EXPECT_EQ(status.error, NetError::kUnsupported);
  EXPECT_FALSE(status.message.empty());
}
