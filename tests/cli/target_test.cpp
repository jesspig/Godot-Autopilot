#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "platform/net.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/session/session.hpp"
#include "services/target/plugin_index.hpp"
#include "services/target/probe.hpp"
#include "services/target/target.hpp"

namespace {

using namespace gda::cli::services::target;

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) {
    return gda::cli::platform::path_absolute(configured);
  }
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_absolute(gda::cli::platform::path_join(current, "gda_test_tmp"));
}

class TargetTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = gda::cli::platform::path_join(temp_root(), "gda-target-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" + std::to_string(gda::cli::platform::clock_now_millis()));
    std::string error;
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(root_, error)) << error;
    project_ = gda::cli::platform::path_join(root_, "project");
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(project_, error)) << error;
    clear_endpoint_alive_cache();
  }

  void TearDown() override {
    std::string error;
    gda::cli::platform::fs_remove_tree(root_, error);
    clear_endpoint_alive_cache();
  }

  void write_record(const std::string& name, const std::string& body) const {
    const std::string directory = gda::cli::platform::path_join(
        gda::cli::platform::path_join(gda::cli::platform::path_join(root_, "projects"), "demo"), "instances");
    std::string error;
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(directory, error)) << error;
    ASSERT_TRUE(gda::cli::platform::fs_write_file(gda::cli::platform::path_join(directory, name), body, error)) << error;
  }

  std::string json_path(const std::string& path) const {
    std::string escaped;
    for (const char ch : path) {
      if (ch == '\\' || ch == '"') escaped.push_back('\\');
      escaped.push_back(ch);
    }
    return escaped;
  }

  std::string root_;
  std::string project_;
};

class ScriptChannel : public gda::cli::services::session::Channel {
 public:
  std::vector<std::string> script;
  std::size_t writes = 0;

  bool write_all(std::string_view, std::string& error) override {
    error.clear();
    ++writes;
    return true;
  }

  bool read_some(std::string& out, int, bool& closed, std::string& error) override {
    error.clear();
    closed = false;
    if (script.empty()) {
      out.clear();
      return true;
    }
    out = script.front();
    script.erase(script.begin());
    return true;
  }

  void close() override {}
};

TargetContext empty_context() { return TargetContext(); }

}  // namespace

TEST_F(TargetTest, PluginIndexReadsRecordsAndFindsThemByProjectAndPort) {
  write_record("a.json", std::string(R"({"instance_id":"p)") + std::to_string(gda::cli::platform::process_current_pid()) +
                            R"(","pid":)" + std::to_string(gda::cli::platform::process_current_pid()) +
                            R"(,"project_path":")" + json_path(project_) +
                            R"(","started_at":1,"version":"0.3.8-dev","port":7001,"endpoints":{"ipc":{"kind":"tcp","host":"127.0.0.1","port":7001,"token":"tok"}}})");
  std::vector<PluginInstanceRecord> records;
  ASSERT_TRUE(read_plugin_instance_index(root_, records));
  ASSERT_EQ(records.size(), 1u);
  EXPECT_TRUE(records[0].ipc.present);
  EXPECT_EQ(records[0].native_port(), 7001);
  EXPECT_EQ(records[0].ipc.endpoint.token, "tok");
  EXPECT_NE(find_plugin_record_by_project(records, project_), nullptr);
  EXPECT_NE(find_plugin_record_by_port(records, 7001), nullptr);
}

TEST_F(TargetTest, ResolvesPluginIndexByProject) {
  write_record("a.json", std::string(R"({"instance_id":"p1","pid":)") + std::to_string(gda::cli::platform::process_current_pid()) +
                            R"(,"project_path":")" + json_path(project_) +
                            R"(","started_at":2,"version":"0.3.8-dev","port":7001,"endpoints":{"ipc":{"kind":"tcp","host":"127.0.0.1","port":7001,"token":"tok"}}})");
  TargetSelector selector;
  selector.project = project_;
  const TargetResult result = resolve_native_target(selector, empty_context(), project_, root_);
  ASSERT_TRUE(result.ok) << result.failure.message;
  EXPECT_EQ(result.target.chain, "plugin-index");
  EXPECT_EQ(result.target.source, "project");
  EXPECT_EQ(result.target.port, 7001);
  EXPECT_TRUE(result.target.has_endpoint);
  EXPECT_EQ(result.target.endpoint.port, 7001);
  EXPECT_EQ(result.target.instance_id, "p1");
}

TEST_F(TargetTest, ResolvesCliRegistryWhenThePluginIndexMisses) {
  TargetContext context;
  context.find_live_by_project = [this](std::string_view, InstanceEntry& out) {
    out.id = "cli-1";
    out.project = project_;
    out.port = 7100;
    out.pid = gda::cli::platform::process_current_pid();
    out.started_at = 0;
    return true;
  };
  TargetSelector selector;
  selector.project = project_;
  const TargetResult result = resolve_native_target(selector, context, project_, root_);
  ASSERT_TRUE(result.ok) << result.failure.message;
  EXPECT_EQ(result.target.chain, "cli-registry");
  EXPECT_EQ(result.target.source, "project");
  EXPECT_EQ(result.target.port, 7100);
  EXPECT_EQ(result.target.instance_id, "cli-1");
}

TEST_F(TargetTest, ResolvesByIdFromThePluginIndex) {
  const std::int64_t pid = gda::cli::platform::process_current_pid();
  const std::string socket_path =
      gda::cli::platform::path_join(root_, "gda-7f3a-" + std::to_string(pid) + "-abcdef12.sock");
  write_record("a.json", std::string(R"({"instance_id":"p)") + std::to_string(pid) + R"(","pid":)" + std::to_string(pid) +
                            R"(,"project_path":")" + json_path(project_) +
                            R"(","started_at":2,"version":"0.3.8-dev","endpoints":{"ipc":{"kind":"unix","path":")" +
                            json_path(socket_path) + R"(","token":"tok"}}})");
  TargetSelector selector;
  selector.id = "p" + std::to_string(pid);
  const TargetResult result = resolve_native_target(selector, empty_context(), project_, root_);
  ASSERT_TRUE(result.ok) << result.failure.message;
  EXPECT_EQ(result.target.chain, "id");
  EXPECT_TRUE(result.target.has_endpoint);
  EXPECT_EQ(result.target.endpoint.path, socket_path);
}

TEST_F(TargetTest, ResolvesByIdFromTheCliRegistry) {
  const std::int64_t pid = gda::cli::platform::process_current_pid();
  std::int64_t start = 0;
  ASSERT_TRUE(gda::cli::platform::process_start_time_millis(pid, start));
  TargetContext context;
  context.find_by_id = [pid, start](std::string_view id, InstanceEntry& out) {
    if (id != "cli-9") return false;
    out.id = "cli-9";
    out.project = "irrelevant";
    out.port = 7101;
    out.pid = pid;
    out.started_at = start;
    return true;
  };
  TargetSelector selector;
  selector.id = "cli-9";
  const TargetResult result = resolve_native_target(selector, context, project_, root_);
  ASSERT_TRUE(result.ok) << result.failure.message;
  EXPECT_EQ(result.target.chain, "id");
  EXPECT_EQ(result.target.port, 7101);
  EXPECT_EQ(result.target.instance_id, "cli-9");
}

TEST_F(TargetTest, ResolvesSocketFromThePluginIndex) {
  const std::int64_t pid = gda::cli::platform::process_current_pid();
  const std::string socket_path =
      gda::cli::platform::path_join(root_, "gda-7f3a-" + std::to_string(pid) + "-abcdef12.sock");
  write_record("a.json", std::string(R"({"instance_id":"p)") + std::to_string(pid) + R"(","pid":)" + std::to_string(pid) +
                            R"(,"project_path":")" + json_path(project_) +
                            R"(","started_at":2,"version":"0.3.8-dev","endpoints":{"ipc":{"kind":"unix","path":")" +
                            json_path(socket_path) + R"(","token":"tok"}}})");
  TargetSelector selector;
  selector.socket_text = socket_path;
  const TargetResult result = resolve_native_target(selector, empty_context(), project_, root_);
  ASSERT_TRUE(result.ok) << result.failure.message;
  EXPECT_EQ(result.target.chain, "socket");
  EXPECT_TRUE(result.target.has_endpoint);
  EXPECT_EQ(result.target.endpoint.path, socket_path);
}

TEST_F(TargetTest, ReportsMissingInstanceWithChainAndSource) {
  TargetSelector selector;
  selector.project = project_;
  const TargetResult result = resolve_native_target(selector, empty_context(), project_, root_);
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.failure.exit_code, 2);
  EXPECT_EQ(result.failure.message, "no running Godot Autopilot instance for " + project_);
  EXPECT_EQ(result.failure.chain, "plugin-index,cli-registry");
  EXPECT_EQ(result.failure.source, "project");
}

TEST_F(TargetTest, RejectsMultipleSelectors) {
  TargetSelector selector;
  selector.id = "a";
  selector.project = "b";
  const TargetResult result = resolve_native_target(selector, empty_context(), project_, root_);
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.failure.exit_code, 3);
  EXPECT_EQ(result.failure.message, "use only one of --id/--socket/--port/--project");
}

TEST_F(TargetTest, RejectsLegacyTransportEnvironment) {
  std::string original;
  const bool had = gda::cli::platform::env_get("GODOT_AUTOPILOT_PORT", original);
  ASSERT_TRUE(gda::cli::platform::env_set("GODOT_AUTOPILOT_PORT", "6505"));
  TargetSelector selector;
  selector.project = project_;
  const TargetResult result = resolve_native_target(selector, empty_context(), project_, root_);
  if (had) {
    gda::cli::platform::env_set("GODOT_AUTOPILOT_PORT", original);
  } else {
    gda::cli::platform::env_set("GODOT_AUTOPILOT_PORT", "");
  }
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.failure.exit_code, 3);
  EXPECT_EQ(result.failure.detail_code, "transport_env_refused");
  ASSERT_EQ(result.failure.variables.size(), 1u);
  EXPECT_EQ(result.failure.variables[0], "GODOT_AUTOPILOT_PORT");
}

TEST_F(TargetTest, ReportsUnknownInstance) {
  TargetSelector selector;
  selector.id = "missing-id";
  const TargetResult result = resolve_native_target(selector, empty_context(), project_, root_);
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.failure.message,
            "unknown instance: missing-id (run 'gda editor list' to see running instances)");
}

TEST_F(TargetTest, ReportsStaleInstance) {
  TargetContext context;
  context.find_by_id = [](std::string_view, InstanceEntry& out) {
    out.id = "cli-dead";
    out.port = 7000;
    out.pid = 2147483646;
    out.started_at = 0;
    return true;
  };
  TargetSelector selector;
  selector.id = "cli-dead";
  const TargetResult result = resolve_native_target(selector, context, project_, root_);
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.failure.message,
            "stale instance cli-dead (pid 2147483646) is no longer running; run 'gda editor list' and select a "
            "live instance.");
}

TEST_F(TargetTest, RejectsAmbiguousProject) {
  const std::int64_t pid = gda::cli::platform::process_current_pid();
  for (const char* name : {"a.json", "b.json"}) {
    write_record(name, std::string(R"({"instance_id":")") + name + R"(","pid":)" + std::to_string(pid) +
                            R"(,"project_path":")" + json_path(project_) +
                            R"(","started_at":2,"version":"0.3.8-dev","port":7001,"endpoints":{"ipc":{"kind":"tcp","host":"127.0.0.1","port":7001,"token":"tok"}}})");
  }
  TargetSelector selector;
  selector.project = project_;
  const TargetResult result = resolve_native_target(selector, empty_context(), project_, root_);
  ASSERT_FALSE(result.ok);
  EXPECT_TRUE(result.failure.ambiguous);
  EXPECT_EQ(result.failure.candidates.size(), 2u);
  EXPECT_EQ(result.failure.message, "project " + project_ + " has 2 live instances; select one with --id");
}

TEST(ProbeIdentity, ParsesSocketPathNames) {
  SocketPathIdentity identity;
  ASSERT_TRUE(parse_socket_path_identity("C:\\tmp\\gda-7f3a-1234-abcdef12.sock", identity));
  EXPECT_EQ(identity.pid, 1234);
  EXPECT_EQ(identity.suffix, "abcdef12");
  EXPECT_FALSE(parse_socket_path_identity("/tmp/plain.sock", identity));
  EXPECT_FALSE(parse_socket_path_identity("/tmp/gda-7f3a-0-abcdef12.sock", identity));
  EXPECT_FALSE(parse_socket_path_identity("/tmp/gda-7f3a-1234-xyz.sock", identity));
}

TEST(ProbeLevels, ParsesOnlyLightAndStrict) {
  ProbeLevel level = ProbeLevel::kStrict;
  EXPECT_TRUE(parse_probe_level("", level));
  EXPECT_EQ(level, ProbeLevel::kLight);
  EXPECT_TRUE(parse_probe_level("strict", level));
  EXPECT_EQ(level, ProbeLevel::kStrict);
  EXPECT_FALSE(parse_probe_level("deep", level));
}

TEST(ProbeEndpoints, LightAcceptsAndStrictRejectsASilentListener) {
  std::uint16_t port = 0;
  gda::cli::platform::SocketHandle listener = gda::cli::platform::net_invalid_handle();
  const gda::cli::platform::NetStatus listen = gda::cli::platform::net_listen_loopback(port, listener);
  ASSERT_TRUE(gda::cli::platform::net_ok(listen)) << listen.message;

  gda::cli::services::session::Endpoint endpoint;
  endpoint.kind = gda::cli::services::session::EndpointKind::kTcp;
  endpoint.host = "127.0.0.1";
  endpoint.port = port;

  EXPECT_TRUE(probe_endpoint(endpoint, ProbeLevel::kLight, 500));
  EXPECT_FALSE(probe_endpoint(endpoint, ProbeLevel::kStrict, 100));
  gda::cli::platform::net_close(listener);
}

TEST(ProbeEndpoints, StrictAcceptsAnAuthenticatingPeer) {
  gda::cli::services::session::Endpoint endpoint;
  endpoint.kind = gda::cli::services::session::EndpointKind::kTcp;
  endpoint.host = "127.0.0.1";
  endpoint.port = 6505;
  bool channel_created = false;
  const ChannelFactory factory = [&channel_created](const gda::cli::services::session::Endpoint&, int,
                                                    std::string&) -> std::unique_ptr<gda::cli::services::session::Channel> {
    channel_created = true;
    std::unique_ptr<ScriptChannel> channel(new ScriptChannel());
    channel->script.push_back(gda::cli::services::session::encode_frame(
        R"({"v":1,"kind":"auth_response","id":"auth-1","status":"ok","error":0,"error_message":""})"));
    return std::unique_ptr<gda::cli::services::session::Channel>(channel.release());
  };
  EXPECT_TRUE(probe_endpoint(endpoint, ProbeLevel::kStrict, 100, factory));
  EXPECT_TRUE(channel_created);
}

TEST(ProbeEndpoints, EndpointAliveUsesATtlCache) {
  clear_endpoint_alive_cache();
  EXPECT_FALSE(cached_endpoint_alive(6505));
  prime_endpoint_alive(6505, true);
  EXPECT_TRUE(cached_endpoint_alive(6505));
  clear_endpoint_alive_cache();
  EXPECT_FALSE(cached_endpoint_alive(6505));
}
