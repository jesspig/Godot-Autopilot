#include <gtest/gtest.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "app/commands/context.hpp"
#include "app/commands/domain.hpp"
#include "app/commands/monitor.hpp"
#include "app/commands/trace.hpp"
#include "app/native.hpp"
#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/session/session.hpp"
#include "spec/command_spec.hpp"
#include "spec/parse_options.hpp"

namespace {

using gda::cli::app::ChannelFactory;
using gda::cli::app::CommandContext;
using gda::cli::model::JsonValue;
using gda::cli::services::session::Channel;

class MockChannel : public Channel {
 public:
  std::vector<std::string> writes;
  std::vector<std::string> pending;
  std::string result = "{}";

  std::size_t request_count() const {
    std::size_t count = 0;
    for (const std::string& write : writes) {
      const std::string payload = write.size() > 4 ? write.substr(4) : std::string();
      if (payload.find("\"kind\":\"request\"") != std::string::npos) ++count;
    }
    return count;
  }

  bool write_all(std::string_view bytes, std::string& error) override {
    error.clear();
    writes.push_back(std::string(bytes));
    const std::string payload = bytes.size() > 4 ? std::string(bytes.substr(4)) : std::string();
    JsonValue parsed;
    std::string parse_error;
    if (!gda::cli::model::parse_json(payload, parsed, parse_error)) return true;
    const JsonValue* kind = parsed.find("kind");
    if (kind != nullptr && kind->is_string() && kind->as_string() == "auth") {
      pending.push_back(gda::cli::services::session::encode_frame(
          R"({"v":1,"kind":"auth_response","id":"auth-1","status":"ok","error":0,"error_message":""})"));
      return true;
    }
    const JsonValue* id = parsed.find("id");
    if (id != nullptr && id->is_string()) {
      JsonValue param = JsonValue::object();
      param.set("key", JsonValue::string("result"));
      param.set("value", JsonValue::string(result));
      JsonValue params = JsonValue::array();
      params.push(std::move(param));
      JsonValue response = JsonValue::object();
      response.set("v", JsonValue::number(1));
      response.set("kind", JsonValue::string("response"));
      response.set("id", JsonValue::string("r-" + id->as_string()));
      response.set("status", JsonValue::string("ok"));
      response.set("params", std::move(params));
      pending.push_back(gda::cli::services::session::encode_frame(response.dump_compact()));
    }
    return true;
  }

  bool read_some(std::string& out, int, bool& closed, std::string& error) override {
    error.clear();
    closed = false;
    if (pending.empty()) {
      out.clear();
      return true;
    }
    out = pending.front();
    pending.erase(pending.begin());
    return true;
  }

  void close() override {}
};

class ForwardChannel : public Channel {
 public:
  explicit ForwardChannel(std::shared_ptr<MockChannel> target) : target_(std::move(target)) {}
  bool write_all(std::string_view bytes, std::string& error) override {
    return target_->write_all(bytes, error);
  }
  bool read_some(std::string& out, int timeout, bool& closed, std::string& error) override {
    return target_->read_some(out, timeout, closed, error);
  }
  void close() override { target_->close(); }

 private:
  std::shared_ptr<MockChannel> target_;
};

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_join(current, "gda_test_tmp");
}

class DomainTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = gda::cli::platform::path_join(
        temp_root(), "gda-domain-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
                         std::to_string(gda::cli::platform::clock_now_millis()));
    project_ = gda::cli::platform::path_join(root_, "project");
    std::string error;
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(project_, error)) << error;
    const std::string instances = gda::cli::platform::path_join(
        gda::cli::platform::path_join(gda::cli::platform::path_join(root_, "projects"), "demo"), "instances");
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(instances, error)) << error;
    const std::int64_t pid = gda::cli::platform::process_current_pid();
    const std::string socket_path = gda::cli::platform::path_join(root_, "gda-7f3a-" + std::to_string(pid) + "-abcdef12.sock");
    const std::string record =
        std::string(R"({"instance_id":"p)") + std::to_string(pid) + R"(","pid":)" + std::to_string(pid) +
        R"(,"project_path":")" + json_path(project_) +
        R"(","started_at":2,"version":"0.3.8-dev","endpoints":{"ipc":{"kind":"unix","path":")" +
        json_path(socket_path) + R"(","token":"tok"}}})";
    ASSERT_TRUE(gda::cli::platform::fs_write_file(gda::cli::platform::path_join(instances, "a.json"), record, error)) << error;
    instance_id_ = "p" + std::to_string(pid);
  }

  void TearDown() override {
    std::string error;
    gda::cli::platform::fs_remove_tree(root_, error);
  }

  std::string json_path(const std::string& path) const {
    std::string escaped;
    for (const char ch : path) {
      if (ch == '\\' || ch == '"') escaped.push_back('\\');
      escaped.push_back(ch);
    }
    return escaped;
  }

  CommandContext context(std::initializer_list<const char*> argv) {
    std::vector<std::string> args;
    for (const char* item : argv) args.push_back(item);
    gda::cli::spec::ParseFailure failure;
    gda::cli::spec::parse_global_options(args, options_, failure);
    CommandContext context;
    context.options = &options_;
    context.cwd = project_;
    context.plugin_root = root_;
    context.cli_home = gda::cli::platform::path_join(root_, "cli");
    return context;
  }

  ChannelFactory factory(std::shared_ptr<MockChannel> channel) {
    return [channel](const gda::cli::services::session::Endpoint&, int, std::string&) {
      return std::unique_ptr<Channel>(new ForwardChannel(channel));
    };
  }

  CommandContext command_context(const gda::cli::spec::CommandSpec& command,
                                std::initializer_list<const char*> argv) {
    std::vector<std::string> args;
    for (const char* item : argv) args.push_back(item);
    gda::cli::spec::ParseFailure failure;
    EXPECT_TRUE(gda::cli::spec::parse_options(command, args, options_, failure)) << failure.message;
    CommandContext context;
    context.options = &options_;
    context.cwd = project_;
    context.plugin_root = root_;
    context.cli_home = gda::cli::platform::path_join(root_, "cli");
    return context;
  }

  std::string root_;
  std::string project_;
  std::string instance_id_;
  gda::cli::spec::OptionsView options_;
};

}  // namespace

TEST_F(DomainTest, HighRiskCommandRequiresConfirmationAndSendsNothing) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  CommandContext ctx = context({id_flag.c_str()});
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("script.delete");
  ASSERT_NE(command, nullptr);
  EXPECT_EQ(command->risk, gda::cli::spec::RiskLevel::kHigh);
  const int code = gda::cli::app::domain_command(ctx, *command, "delete", {"res://x.gd"}, factory(channel));
  EXPECT_EQ(code, 4);
  EXPECT_TRUE(channel->writes.empty());
}

TEST_F(DomainTest, ConfirmedHighRiskCommandSendsOneRequest) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  CommandContext ctx = context({id_flag.c_str(), "--confirm"});
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("script.delete");
  ASSERT_NE(command, nullptr);
  const int code = gda::cli::app::domain_command(ctx, *command, "delete", {"res://x.gd"}, factory(channel));
  EXPECT_EQ(code, 0);
  EXPECT_EQ(channel->request_count(), 1u);
}

TEST_F(DomainTest, JobGetReportsTheUsageContract) {
  auto channel = std::make_shared<MockChannel>();
  CommandContext ctx = context({"job"});
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("job.get");
  ASSERT_NE(command, nullptr);
  const int code = gda::cli::app::domain_command(ctx, *command, "get", {"abc"}, factory(channel));
  EXPECT_EQ(code, 3);
  EXPECT_TRUE(channel->writes.empty());
}

TEST_F(DomainTest, TraceExportRejectsUnknownFormats) {
  auto channel = std::make_shared<MockChannel>();
  CommandContext ctx = context({"--export-format=yaml"});
  EXPECT_EQ(gda::cli::app::trace_export(ctx, {}), 3);
}

namespace {

struct SentRequest {
  std::string method;
  std::map<std::string, std::string> params;
  bool found = false;
};

SentRequest last_request(const std::shared_ptr<MockChannel>& channel) {
  SentRequest request;
  for (std::size_t index = channel->writes.size(); index > 0; --index) {
    const std::string& write = channel->writes[index - 1];
    const std::string payload = write.size() > 4 ? write.substr(4) : std::string();
    JsonValue parsed;
    std::string error;
    if (!gda::cli::model::parse_json(payload, parsed, error)) continue;
    const JsonValue* kind = parsed.find("kind");
    if (kind == nullptr || !kind->is_string() || kind->as_string() != "request") continue;
    const JsonValue* method = parsed.find("method");
    const JsonValue* params = parsed.find("params");
    if (method == nullptr || !method->is_string() || params == nullptr || !params->is_array()) continue;
    request.method = method->as_string();
    for (const JsonValue& item : params->items()) {
      const JsonValue* key = item.find("key");
      const JsonValue* value = item.find("value");
      if (key == nullptr || !key->is_string() || value == nullptr) continue;
      request.params[key->as_string()] = value->is_string() ? value->as_string() : value->dump_compact();
    }
    request.found = true;
    return request;
  }
  return request;
}

}  // namespace

TEST_F(DomainTest, SceneAddMapsParentFlagToParentPath) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("scene.add");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "Node2D", "--parent=Root", "--type=Sprite2D"});
  const int code = gda::cli::app::domain_command(ctx, *command, "add", {"Node2D"}, factory(channel));
  EXPECT_EQ(code, 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.params.at("tool"), "create_scene_node");
  ASSERT_TRUE(request.params.count("parent_path"));
  EXPECT_EQ(request.params.at("parent_path"), "Root");
  ASSERT_TRUE(request.params.count("type"));
  EXPECT_EQ(request.params.at("type"), "Sprite2D");
  EXPECT_EQ(request.params.count("parent"), 0u);
}

TEST_F(DomainTest, GameStartInjectsPlayAction) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("game.start");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "--confirm", "--path=res://main.tscn"});
  const int code = gda::cli::app::domain_command(ctx, *command, "start", {}, factory(channel));
  EXPECT_EQ(code, 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.params.at("tool"), "editor_scene_control");
  ASSERT_TRUE(request.params.count("action"));
  EXPECT_EQ(request.params.at("action"), "play");
  ASSERT_TRUE(request.params.count("path"));
  EXPECT_EQ(request.params.at("path"), "res://main.tscn");
}

TEST_F(DomainTest, SceneNodeParsesPropsIntoPropertiesObject) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("scene.node");
  ASSERT_NE(command, nullptr);
  CommandContext ctx =
      command_context(*command, {id_flag.c_str(), "--type=Node2D", "--props={\"visible\":false}"});
  const int code = gda::cli::app::domain_command(ctx, *command, "node", {}, factory(channel));
  EXPECT_EQ(code, 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  ASSERT_TRUE(request.params.count("properties"));
  EXPECT_EQ(request.params.at("properties"), "{\"visible\":false}");
  EXPECT_EQ(request.params.count("props"), 0u);
}

TEST_F(DomainTest, ScriptCreateMapsSourceToSourceCode) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("script.create");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "res://x.gd", "--extends=Node", "--source=extends Node"});
  const int code = gda::cli::app::domain_command(ctx, *command, "create", {"res://x.gd"}, factory(channel));
  EXPECT_EQ(code, 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.params.at("tool"), "create_script");
  ASSERT_TRUE(request.params.count("source_code"));
  EXPECT_EQ(request.params.at("source_code"), "extends Node");
  ASSERT_TRUE(request.params.count("extends"));
  EXPECT_EQ(request.params.at("extends"), "Node");
  EXPECT_EQ(request.params.count("source"), 0u);
}

TEST_F(DomainTest, SceneSaveSwitchesActionWhenPathIsGiven) {
  auto plain_channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("scene.save");
  ASSERT_NE(command, nullptr);
  CommandContext plain_ctx = command_context(*command, {id_flag.c_str()});
  EXPECT_EQ(gda::cli::app::domain_command(plain_ctx, *command, "save", {}, factory(plain_channel)), 0);
  const SentRequest plain = last_request(plain_channel);
  ASSERT_TRUE(plain.found);
  EXPECT_EQ(plain.params.at("action"), "save");

  auto backup_channel = std::make_shared<MockChannel>();
  CommandContext path_ctx = command_context(*command, {id_flag.c_str(), "--path=res://copy.tscn"});
  EXPECT_EQ(gda::cli::app::domain_command(path_ctx, *command, "save", {}, factory(backup_channel)), 0);
  const SentRequest saved = last_request(backup_channel);
  ASSERT_TRUE(saved.found);
  EXPECT_EQ(saved.params.at("action"), "save_as");
  EXPECT_EQ(saved.params.at("path"), "res://copy.tscn");
}

TEST_F(DomainTest, TestListSendsKindConstant) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  CommandContext ctx = context({id_flag.c_str()});
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("test.list");
  ASSERT_NE(command, nullptr);
  EXPECT_EQ(gda::cli::app::domain_command(ctx, *command, "list", {}, factory(channel)), 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.params.at("tool"), "resource_query");
  EXPECT_EQ(request.params.at("action"), "list");
  EXPECT_EQ(request.params.at("kind"), "tests");
}


TEST_F(DomainTest, SceneSignalSwitchesToDisconnectTool) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("scene.signal");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(
      *command, {id_flag.c_str(), "--disconnect", "--from=A", "--signal=hit", "--to=B", "--method=on_hit",
                 "--no-persist"});
  EXPECT_EQ(gda::cli::app::domain_command(ctx, *command, "signal", {}, factory(channel)), 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.params.at("tool"), "signal_disconnect");
  EXPECT_EQ(request.params.at("source_path"), "A");
  EXPECT_EQ(request.params.at("target_path"), "B");
  EXPECT_EQ(request.params.at("persist"), "false");
}

TEST_F(DomainTest, GameInputSpreadsEventObjectButKeepsQueueAction) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("game.input");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(
      *command, {id_flag.c_str(), "--confirm", "--event={\"action\":\"jump\",\"key\":\"space\"}",
                 "--duration=120"});
  EXPECT_EQ(gda::cli::app::domain_command(ctx, *command, "input", {}, factory(channel)), 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.params.at("tool"), "game_input");
  EXPECT_EQ(request.params.at("action"), "queue");
  EXPECT_EQ(request.params.at("key"), "space");
  EXPECT_EQ(request.params.at("duration_ms"), "120");
}

TEST_F(DomainTest, ScriptExecParsesSourceAsJsonString) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("script.exec");
  ASSERT_NE(command, nullptr);
  CommandContext ctx =
      command_context(*command, {id_flag.c_str(), "--confirm", "--source=\"print(1)\""});
  EXPECT_EQ(gda::cli::app::domain_command(ctx, *command, "exec", {}, factory(channel)), 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.params.at("tool"), "execute_script");
  EXPECT_EQ(request.params.at("source_code"), "print(1)");
}

TEST_F(DomainTest, MonitorSessionsPaginatesLocally) {
  auto channel = std::make_shared<MockChannel>();
  channel->result = R"({"sessions":[{"id":"a"},{"id":"b"},{"id":"c"}]})";
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("monitor.sessions");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "--limit=2", "--cursor=1"});
  EXPECT_EQ(gda::cli::app::monitor_command(ctx, "sessions", {}, factory(channel)), 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.params.at("tool"), "game_monitor");
  EXPECT_EQ(request.params.at("action"), "sessions");
  EXPECT_EQ(request.params.count("limit"), 0u);
  EXPECT_EQ(request.params.count("cursor"), 0u);
}

TEST_F(DomainTest, MonitorExportNormalizesTheImagePath) {
  auto channel = std::make_shared<MockChannel>();
  channel->result = R"({"session_id":"s1","image_path":"res://monitor"})";
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("monitor.export");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "s1", "--image=shots/a"});
  EXPECT_EQ(gda::cli::app::monitor_command(ctx, "export", {"s1"}, factory(channel)), 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.params.at("action"), "export");
  EXPECT_EQ(request.params.at("session"), "s1");
}
