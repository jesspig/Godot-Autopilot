#include <gtest/gtest.h>

#include <string>

#include "core/storage/project_store.hpp"
#include "core/transport/ipc_endpoint.hpp"

namespace {

constexpr const char *kProjectPath = "C:/projects/sample_game";
constexpr const char *kSuffix = "a1b2c3d4";
constexpr int kPid = 4242;

} // namespace

TEST(IpcEndpointTest, DerivesRunDirSocketWithNameHashPidAndSuffix) {
  const std::string hash = godot_autopilot::ProjectStore::project_path_hash(kProjectPath);
  const std::string path = godot_autopilot::ipc_endpoint::derive_socket_path(
      "sample_game", kProjectPath, "C:/gda/run", "C:/local/gda", kPid, kSuffix);
  EXPECT_NE(path.find("sample_game-" + hash + "-4242-a1b2c3d4.sock"), std::string::npos);
  EXPECT_NE(path.find("gda"), std::string::npos);
  EXPECT_LE(path.size(), godot_autopilot::ipc_endpoint::kMaxSocketPathChars);
}

TEST(IpcEndpointTest, DifferentPidOrSuffixProducesDifferentSocket) {
  const std::string base = godot_autopilot::ipc_endpoint::derive_socket_path(
      "sample_game", kProjectPath, "C:/gda/run", "C:/local/gda", kPid, kSuffix);
  const std::string other_pid = godot_autopilot::ipc_endpoint::derive_socket_path(
      "sample_game", kProjectPath, "C:/gda/run", "C:/local/gda", 4243, kSuffix);
  const std::string other_suffix = godot_autopilot::ipc_endpoint::derive_socket_path(
      "sample_game", kProjectPath, "C:/gda/run", "C:/local/gda", kPid, "deadbeef");
  EXPECT_NE(base, other_pid);
  EXPECT_NE(base, other_suffix);
}

TEST(IpcEndpointTest, LongRunDirFallsBackToHashPidAndSuffix) {
  const std::string hash = godot_autopilot::ProjectStore::project_path_hash(kProjectPath);
  const std::string long_run(120, 'x');
  const std::string path = godot_autopilot::ipc_endpoint::derive_socket_path(
      "sample_game", kProjectPath, long_run, "C:/local/gda", kPid, kSuffix);
  const std::string forward = "C:/local/gda/" + hash + "-4242-a1b2c3d4.sock";
  const std::string backward = "C:/local/gda\\" + hash + "-4242-a1b2c3d4.sock";
  EXPECT_TRUE(path == forward || path == backward);
  EXPECT_EQ(path.find("sample_game"), std::string::npos);
  EXPECT_LE(path.size(), godot_autopilot::ipc_endpoint::kMaxSocketPathChars);
}

TEST(IpcEndpointTest, SanitizesProjectNameAndHandlesEmpty) {
  const std::string sanitized = godot_autopilot::ProjectStore::sanitize_project_name("my game");
  const std::string path = godot_autopilot::ipc_endpoint::derive_socket_path(
      "my game", kProjectPath, "C:/gda/run", "C:/local/gda", kPid, kSuffix);
  EXPECT_NE(path.find(sanitized), std::string::npos);
  const std::string fallback_name = godot_autopilot::ipc_endpoint::derive_socket_path(
      "", kProjectPath, "C:/gda/run", "C:/local/gda", kPid, kSuffix);
  EXPECT_NE(fallback_name.find("project-"), std::string::npos);
  EXPECT_NE(fallback_name.find("-4242-a1b2c3d4.sock"), std::string::npos);
}

TEST(IpcEndpointTest, GeneratedSuffixIsEightHexCharacters) {
  const std::string suffix = godot_autopilot::ipc_endpoint::generate_socket_suffix();
  EXPECT_EQ(suffix.size(), godot_autopilot::ipc_endpoint::kSocketSuffixChars);
  for (const char ch : suffix) {
    EXPECT_TRUE((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'));
  }
}
