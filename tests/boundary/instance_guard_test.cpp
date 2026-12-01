#include "core/storage/instance_guard.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using godot_autopilot::InstanceCandidate;
using godot_autopilot::InstanceConflict;
using godot_autopilot::InstanceGuard;

namespace {

class ScopedEnv {
public:
  explicit ScopedEnv(const char *name) : name_(name) {
    const char *existing = std::getenv(name_.c_str());
    if (existing != nullptr) {
      was_set_ = true;
      previous_ = existing;
    }
    unset();
  }

  ~ScopedEnv() {
    if (was_set_) {
      set(previous_.c_str());
    } else {
      unset();
    }
  }

  ScopedEnv(const ScopedEnv &) = delete;
  ScopedEnv &operator=(const ScopedEnv &) = delete;

  void set(const char *value) {
#ifdef _WIN32
    _putenv_s(name_.c_str(), value);
#else
    setenv(name_.c_str(), value, 1);
#endif
  }

  void unset() {
#ifdef _WIN32
    _putenv_s(name_.c_str(), "");
#else
    unsetenv(name_.c_str());
#endif
  }

private:
  std::string name_;
  std::string previous_;
  bool was_set_{false};
};

int current_process_id() {
#ifdef _WIN32
  return static_cast<int>(_getpid());
#else
  return static_cast<int>(getpid());
#endif
}

InstanceCandidate make_candidate(const std::string &project_path, int pid,
                                  int port, bool process_alive,
                                  bool ipc_reachable) {
  InstanceCandidate candidate;
  candidate.instance_id = "gda-test-instance";
  candidate.project_path = project_path;
  candidate.pid = pid;
  candidate.port = port;
  candidate.host = "127.0.0.1";
  candidate.process_alive = process_alive;
  candidate.port_in_use = !ipc_reachable;
  candidate.ipc_reachable = ipc_reachable;
  return candidate;
}

class PortHolder {
public:
  PortHolder() {
#ifdef _WIN32
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
    handle_ = socket(AF_INET, SOCK_STREAM, 0);
#else
    handle_ = socket(AF_INET, SOCK_STREAM, 0);
#endif
    sockaddr_in address;
    std::memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = 0;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (handle_ == kInvalid) {
      return;
    }
    if (bind(handle_, reinterpret_cast<sockaddr *>(&address),
             sizeof(address)) != 0) {
      return;
    }
    listen(handle_, 1);
    sockaddr_in bound;
    std::memset(&bound, 0, sizeof(bound));
    socklen_t length = sizeof(bound);
    if (getsockname(handle_, reinterpret_cast<sockaddr *>(&bound), &length) !=
        0) {
      return;
    }
    port_ = ntohs(bound.sin_port);
  }

  ~PortHolder() {
    if (handle_ != kInvalid) {
#ifdef _WIN32
      closesocket(handle_);
      WSACleanup();
#else
      ::close(handle_);
#endif
    }
  }

  int port() const { return port_; }

private:
#ifdef _WIN32
  static constexpr SOCKET kInvalid = INVALID_SOCKET;
  SOCKET handle_{INVALID_SOCKET};
#else
  static constexpr int kInvalid = -1;
  int handle_{-1};
#endif
  int port_{0};
};

} // namespace

TEST(InstanceGuardTest, SameProjectWithListeningPortIsAConflict) {
  const std::vector<InstanceCandidate> candidates = {
      make_candidate("C:/projects/Demo", 4242, 9527, true, true)};
  const InstanceConflict conflict =
      InstanceGuard::evaluate(candidates, "C:/projects/Demo");
  EXPECT_TRUE(conflict.conflict);
  EXPECT_EQ(conflict.candidate.pid, 4242);
  EXPECT_EQ(conflict.candidate.port, 9527);
}

TEST(InstanceGuardTest, SameProjectWithReleasedPortIsNotAConflict) {
  const std::vector<InstanceCandidate> candidates = {
      make_candidate("C:/projects/Demo", 4242, 9527, true, false)};
  const InstanceConflict conflict =
      InstanceGuard::evaluate(candidates, "C:/projects/Demo");
  EXPECT_FALSE(conflict.conflict);
}

TEST(InstanceGuardTest, OtherProjectIsNotAConflict) {
  const std::vector<InstanceCandidate> candidates = {
      make_candidate("C:/projects/Other", 4242, 9527, true, true)};
  const InstanceConflict conflict =
      InstanceGuard::evaluate(candidates, "C:/projects/Demo");
  EXPECT_FALSE(conflict.conflict);
}

TEST(InstanceGuardTest, DeadProcessIsNotAConflict) {
  const std::vector<InstanceCandidate> candidates = {
      make_candidate("C:/projects/Demo", 4242, 9527, false, true)};
  const InstanceConflict conflict =
      InstanceGuard::evaluate(candidates, "C:/projects/Demo");
  EXPECT_FALSE(conflict.conflict);
}

TEST(InstanceGuardTest, EmptyCandidateListIsNotAConflict) {
  const InstanceConflict conflict =
      InstanceGuard::evaluate({}, "C:/projects/Demo");
  EXPECT_FALSE(conflict.conflict);
}

TEST(InstanceGuardTest, ConflictIsReportedForTheFirstLiveCandidate) {
  const std::vector<InstanceCandidate> candidates = {
      make_candidate("C:/projects/Other", 1111, 9528, true, true),
      make_candidate("C:/projects/Demo", 2222, 9529, true, false),
      make_candidate("C:/projects/Demo", 3333, 9530, true, true),
      make_candidate("C:/projects/Demo", 4444, 9531, true, true)};
  const InstanceConflict conflict =
      InstanceGuard::evaluate(candidates, "C:/projects/Demo");
  EXPECT_TRUE(conflict.conflict);
  EXPECT_EQ(conflict.candidate.pid, 3333);
  EXPECT_EQ(conflict.candidate.port, 9530);
}

TEST(InstanceGuardTest, SameProjectIgnoresSeparatorAndTrailingSlash) {
  EXPECT_TRUE(
      InstanceGuard::same_project("C:/projects/Demo", "C:\\projects\\Demo\\"));
  EXPECT_TRUE(InstanceGuard::same_project("C:/projects/Demo", "C:/projects/Demo/"));
  EXPECT_FALSE(InstanceGuard::same_project("C:/projects/Demo", "C:/projects/Demo2"));
  EXPECT_FALSE(InstanceGuard::same_project("", "C:/projects/Demo"));
}

TEST(InstanceGuardTest, SameProjectIgnoresCaseOnWindowsOnly) {
#ifdef _WIN32
  EXPECT_TRUE(InstanceGuard::same_project("C:/projects/Demo", "c:/projects/demo"));
#else
  EXPECT_FALSE(
      InstanceGuard::same_project("C:/projects/Demo", "c:/projects/demo"));
#endif
}

TEST(InstanceGuardTest, MultiInstanceEnabledValuesAreAccepted) {
  const std::string env_name = InstanceGuard::multi_instance_env_name();
  ScopedEnv env(env_name.c_str());
  for (const char *value : {"1", "true", "on", "yes"}) {
    env.set(value);
    EXPECT_TRUE(InstanceGuard::multi_instance_allowed()) << value;
    const std::string decorated = " \t\n" + std::string(value) + "\r\v\f ";
    env.set(decorated.c_str());
    EXPECT_TRUE(InstanceGuard::multi_instance_allowed()) << decorated;
  }
  env.set(" \tTrUe\r\n");
  EXPECT_TRUE(InstanceGuard::multi_instance_allowed());
}

TEST(InstanceGuardTest, MultiInstanceUnknownValuesAreRefused) {
  const std::string env_name = InstanceGuard::multi_instance_env_name();
  ScopedEnv env(env_name.c_str());
  env.unset();
  EXPECT_FALSE(InstanceGuard::multi_instance_allowed());

  const std::vector<std::string> unknown = {
      "", "   ", "0", "false", "off", "no", "2", "garbage", "true0", "yes0",
      " \tFALSE\r\n", "TRUE!", std::string("\xff\xfe")};
  for (const std::string &value : unknown) {
    env.set(value.c_str());
    EXPECT_FALSE(InstanceGuard::multi_instance_allowed()) << value;
  }
}

TEST(InstanceGuardTest, MultiInstanceEnvNameAndEnabledSetAreAnchored) {
  EXPECT_EQ(InstanceGuard::multi_instance_env_name(),
            "GODOT_AUTOPILOT_ALLOW_MULTI_INSTANCE");
  const std::string env_name = InstanceGuard::multi_instance_env_name();
  ScopedEnv env(env_name.c_str());
  for (const char *value : {"1", "true", "on", "yes"}) {
    env.set(value);
    EXPECT_TRUE(InstanceGuard::multi_instance_allowed()) << value;
  }
  for (const char *value : {"0", "false", "off", "no"}) {
    env.set(value);
    EXPECT_FALSE(InstanceGuard::multi_instance_allowed()) << value;
  }
}

TEST(InstanceGuardTest, ConflictMessageNamesThePidAndTheExemption) {
  const InstanceConflict conflict{true,
                                   make_candidate("C:/projects/Demo", 4242, 9527,
                                                  true, true)};
  const std::string message = InstanceGuard::conflict_message(conflict);
  EXPECT_NE(message.find("4242"), std::string::npos);
  EXPECT_NE(message.find("IPC endpoint"), std::string::npos);
  EXPECT_NE(message.find(InstanceGuard::multi_instance_env_name()),
            std::string::npos);
  EXPECT_EQ(message.find("api_token"), std::string::npos);
}

TEST(InstanceGuardTest, ProcessLivenessFollowsTheCurrentProcess) {
  EXPECT_TRUE(godot_autopilot::process_is_alive(current_process_id()));
  EXPECT_FALSE(godot_autopilot::process_is_alive(0));
  EXPECT_FALSE(godot_autopilot::process_is_alive(-1));
}

TEST(InstanceGuardTest, PortProbeDetectsAnOccupiedPort) {
  PortHolder holder;
  ASSERT_GT(holder.port(), 0);
  EXPECT_TRUE(godot_autopilot::port_is_in_use(holder.port(), "127.0.0.1"));
}

TEST(InstanceGuardTest, PortProbeRejectsInvalidPorts) {
  EXPECT_FALSE(godot_autopilot::port_is_in_use(0, "127.0.0.1"));
  EXPECT_FALSE(godot_autopilot::port_is_in_use(-1, "127.0.0.1"));
  EXPECT_FALSE(godot_autopilot::port_is_in_use(70000, "127.0.0.1"));
}
