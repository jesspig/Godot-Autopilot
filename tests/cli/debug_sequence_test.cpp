#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include "app/commands/context.hpp"
#include "app/commands/debug_sequences.hpp"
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
  std::vector<std::string> results;
  std::size_t served = 0;

  std::size_t request_count() const {
    std::size_t count = 0;
    for (const std::string& write : writes) {
      const std::string payload = write.size() > 4 ? write.substr(4) : std::string();
      if (payload.find("\"kind\":\"request\"") != std::string::npos) ++count;
    }
    return count;
  }

  std::string next_result() {
    if (served < results.size()) return results[served++];
    ++served;
    return std::string("{}");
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
      JsonValue response = JsonValue::object();
      response.set("v", JsonValue::number(1));
      response.set("kind", JsonValue::string("response"));
      response.set("id", JsonValue::string("r-" + id->as_string()));
      response.set("status", JsonValue::string("ok"));
      JsonValue param = JsonValue::object();
      param.set("key", JsonValue::string("result"));
      param.set("value", JsonValue::string(next_result()));
      JsonValue params = JsonValue::array();
      params.push(std::move(param));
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

class StdoutCapture {
 public:
  explicit StdoutCapture(const std::string& path) : path_(path) {
    std::fflush(stdout);
    std::FILE* file = std::fopen(path_.c_str(), "wb");
    if (file == nullptr) return;
#if defined(_WIN32)
    saved_ = _dup(_fileno(stdout));
    _dup2(_fileno(file), _fileno(stdout));
#else
    saved_ = dup(fileno(stdout));
    dup2(fileno(file), fileno(stdout));
#endif
    std::fclose(file);
    active_ = true;
  }

  ~StdoutCapture() { finish(); }

  std::string finish() {
    if (!active_) return std::string();
    std::fflush(stdout);
#if defined(_WIN32)
    _dup2(saved_, _fileno(stdout));
    _close(saved_);
#else
    dup2(saved_, fileno(stdout));
    close(saved_);
#endif
    saved_ = -1;
    active_ = false;
    std::string text;
    std::string error;
    gda::cli::platform::fs_read_file(path_, text, error);
    return text;
  }

 private:
  std::string path_;
  int saved_ = -1;
  bool active_ = false;
};

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_join(current, "gda_test_tmp");
}

JsonValue parse_json_text(const std::string& text) {
  JsonValue value;
  std::string error;
  if (!gda::cli::model::parse_json(text, value, error)) return JsonValue::null_value();
  return value;
}

std::string text_at(const JsonValue& value, std::string_view key) {
  const JsonValue* field = value.find(key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

double number_at(const JsonValue& value, std::string_view key) {
  const JsonValue* field = value.find(key);
  if (field == nullptr || !field->is_number()) return -1.0;
  return field->as_number();
}

bool bool_at(const JsonValue& value, std::string_view key) {
  const JsonValue* field = value.find(key);
  if (field == nullptr || !field->is_boolean()) return false;
  return field->as_boolean();
}

struct SentRequest {
  std::string method;
  std::map<std::string, std::string> params;
  double deadline_ms = 0.0;
  bool found = false;
};

std::vector<SentRequest> requests(const std::shared_ptr<MockChannel>& channel) {
  std::vector<SentRequest> out;
  for (const std::string& write : channel->writes) {
    const std::string payload = write.size() > 4 ? write.substr(4) : std::string();
    JsonValue parsed;
    std::string error;
    if (!gda::cli::model::parse_json(payload, parsed, error)) continue;
    const JsonValue* kind = parsed.find("kind");
    if (kind == nullptr || !kind->is_string() || kind->as_string() != "request") continue;
    const JsonValue* method = parsed.find("method");
    const JsonValue* params = parsed.find("params");
    if (method == nullptr || !method->is_string() || params == nullptr || !params->is_array()) continue;
    SentRequest request;
    request.method = method->as_string();
    for (const JsonValue& item : params->items()) {
      const JsonValue* key = item.find("key");
      const JsonValue* value = item.find("value");
      if (key == nullptr || !key->is_string() || value == nullptr) continue;
      request.params[key->as_string()] = value->is_string() ? value->as_string() : value->dump_compact();
    }
    request.deadline_ms = number_at(parsed, "deadline_ms");
    request.found = true;
    out.push_back(request);
  }
  return out;
}

class DebugSequenceTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = gda::cli::platform::path_join(
        temp_root(), "gda-debug-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
                         std::to_string(gda::cli::platform::clock_now_millis()));
    project_ = gda::cli::platform::path_join(root_, "project");
    std::string error;
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(project_, error)) << error;
    const std::string instances = gda::cli::platform::path_join(
        gda::cli::platform::path_join(gda::cli::platform::path_join(root_, "projects"), "demo"), "instances");
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(instances, error)) << error;
    const std::int64_t pid = gda::cli::platform::process_current_pid();
    const std::string socket_path =
        gda::cli::platform::path_join(root_, "gda-7f3a-" + std::to_string(pid) + "-abcdef12.sock");
    const std::string record =
        std::string(R"({"instance_id":"p)") + std::to_string(pid) + R"(","pid":)" + std::to_string(pid) +
        R"(,"project_path":")" + json_path(project_) +
        R"(","started_at":2,"version":"0.3.8-dev","endpoints":{"ipc":{"kind":"unix","path":")" +
        json_path(socket_path) + R"(","token":"tok"}}})";
    ASSERT_TRUE(gda::cli::platform::fs_write_file(gda::cli::platform::path_join(instances, "a.json"), record, error))
        << error;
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

  std::string capture_path(const std::string& name) const {
    return gda::cli::platform::path_join(root_, name);
  }

  std::string root_;
  std::string project_;
  std::string instance_id_;
  gda::cli::spec::OptionsView options_;
};

}  // namespace

TEST_F(DebugSequenceTest, StatusCombinesEditorGameAndTrace) {
  auto channel = std::make_shared<MockChannel>();
  channel->results = {
      R"({"editor":"ready"})",
      R"({"running":true})",
      R"({"trace_id":"t-1","traceparent":"00-aaa-bbb-01","span_id":"bbb","parent_span":"pp","flags":"01"})",
  };
  const std::string id_flag = "--id=" + instance_id_;
  CommandContext ctx = context({id_flag.c_str()});
  StdoutCapture capture(capture_path("status.out"));
  const int code = gda::cli::app::debug_sequence(ctx, "status", {}, factory(channel));
  const std::string output = capture.finish();
  EXPECT_EQ(code, 0);
  const std::vector<SentRequest> sent = requests(channel);
  ASSERT_EQ(sent.size(), 3u);
  EXPECT_EQ(sent[0].method, "call.start");
  EXPECT_EQ(sent[0].params.at("tool"), "system_status");
  EXPECT_EQ(sent[0].params.size(), 1u);
  EXPECT_EQ(sent[1].method, "call.start");
  EXPECT_EQ(sent[1].params.at("tool"), "get_game_state");
  ASSERT_TRUE(sent[1].params.count("action"));
  EXPECT_EQ(sent[1].params.at("action"), "status");
  EXPECT_EQ(sent[2].method, "trace.get");
  EXPECT_EQ(sent[2].params.size(), 0u);

  const JsonValue envelope = parse_json_text(output);
  ASSERT_TRUE(envelope.is_object());
  EXPECT_EQ(text_at(envelope, "command"), "debug.status");
  EXPECT_TRUE(bool_at(envelope, "ok"));
  const JsonValue* data = envelope.find("data");
  ASSERT_NE(data, nullptr);
  ASSERT_TRUE(data->is_object());
  EXPECT_EQ(text_at(*data, "instance_id"), instance_id_);
  EXPECT_EQ(text_at(*data, "trace_id"), "t-1");
  const JsonValue* trace = data->find("trace");
  ASSERT_NE(trace, nullptr);
  EXPECT_EQ(text_at(*trace, "span_id"), "bbb");
  const JsonValue* steps = data->find("steps");
  ASSERT_NE(steps, nullptr);
  ASSERT_EQ(steps->size(), 2u);
  EXPECT_EQ(text_at(steps->items()[0], "name"), "editor");
  EXPECT_EQ(text_at(steps->items()[0], "tool"), "system_status");
  EXPECT_EQ(text_at(steps->items()[1], "tool"), "get_game_state");
  EXPECT_EQ(text_at(steps->items()[1], "status"), "ok");
  EXPECT_EQ(text_at(steps->items()[1], "request_id"), "");
  const JsonValue* local = data->find("local_trace");
  ASSERT_NE(local, nullptr);
  EXPECT_EQ(number_at(*local, "schema_version"), 4.0);
  EXPECT_EQ(number_at(*local, "calls"), 0.0);
  const JsonValue* meta = envelope.find("meta");
  ASSERT_NE(meta, nullptr);
  EXPECT_EQ(text_at(*meta, "instance_id"), instance_id_);
  EXPECT_EQ(text_at(*meta, "trace_id"), "t-1");
}

TEST_F(DebugSequenceTest, ErrorsAppliesLimitAndSumsTheWatermark) {
  auto channel = std::make_shared<MockChannel>();
  channel->results = {
      R"({"entries":[{"message":"a"},{"message":"b"}],"new_errors_since_last_call":3})",
      R"({"entries":[{"message":"c"}],"new_errors_since_last_call":1})",
  };
  const std::string id_flag = "--id=" + instance_id_;
  CommandContext ctx = context({id_flag.c_str(), "--limit=7"});
  StdoutCapture capture(capture_path("errors.out"));
  const int code = gda::cli::app::debug_sequence(ctx, "errors", {}, factory(channel));
  const std::string output = capture.finish();
  EXPECT_EQ(code, 0);
  const std::vector<SentRequest> sent = requests(channel);
  ASSERT_EQ(sent.size(), 2u);
  EXPECT_EQ(sent[0].method, "call.start");
  EXPECT_EQ(sent[0].params.at("tool"), "get_debugger_stream");
  EXPECT_EQ(sent[0].params.at("action"), "errors");
  EXPECT_EQ(sent[0].params.at("limit"), "7");
  EXPECT_EQ(sent[1].method, "call.start");
  EXPECT_EQ(sent[1].params.at("tool"), "get_game_log_entries");
  EXPECT_EQ(sent[1].params.at("limit"), "7");
  EXPECT_EQ(sent[1].params.count("action"), 0u);

  const JsonValue envelope = parse_json_text(output);
  const JsonValue* data = envelope.find("data");
  ASSERT_NE(data, nullptr);
  const JsonValue* entries = data->find("entries");
  ASSERT_NE(entries, nullptr);
  EXPECT_EQ(entries->size(), 2u);
  EXPECT_EQ(number_at(*data, "error_count"), 2.0);
  EXPECT_EQ(number_at(*data, "watermark"), 4.0);
  const JsonValue* steps = data->find("steps");
  ASSERT_NE(steps, nullptr);
  ASSERT_EQ(steps->size(), 2u);
  EXPECT_EQ(number_at(steps->items()[0], "new_errors_since_last_call"), 3.0);
}

TEST_F(DebugSequenceTest, ReproRefusesWithoutConfirmAndSendsNothing) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  CommandContext ctx = context({id_flag.c_str(), "--path=res://main.tscn"});
  StdoutCapture capture(capture_path("repro-refused.out"));
  const int code = gda::cli::app::debug_sequence(ctx, "repro", {}, factory(channel));
  const std::string output = capture.finish();
  EXPECT_EQ(code, 4);
  EXPECT_TRUE(channel->writes.empty());
  const JsonValue envelope = parse_json_text(output);
  EXPECT_FALSE(bool_at(envelope, "ok"));
  EXPECT_EQ(text_at(envelope, "command"), "debug.repro");
  const JsonValue* error = envelope.find("error");
  ASSERT_NE(error, nullptr);
  EXPECT_EQ(text_at(*error, "code"), "CONFIRMATION_REQUIRED");
  EXPECT_EQ(text_at(*error, "tool"), "editor_scene_control + game_input + capture");
  EXPECT_EQ(text_at(*error, "risk"), "high");
  EXPECT_EQ(text_at(*error, "target"), "instance:" + instance_id_);
  const JsonValue* args = error->find("args");
  ASSERT_NE(args, nullptr);
  EXPECT_EQ(text_at(*args, "path"), "res://main.tscn");
  EXPECT_EQ(text_at(*args, "target"), "game");
}

TEST_F(DebugSequenceTest, ReproConfirmedRunsFiveStepsInOrder) {
  auto channel = std::make_shared<MockChannel>();
  channel->results = {
      R"({"task_id":"task-play","new_errors_since_last_call":1})",
      R"({"new_errors_since_last_call":2})",
      R"({})",
      R"({"path":"res://shot","task_id":"task-capture"})",
      R"({"entries":[{"message":"boom"}]})",
  };
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("debug.repro");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command,
                                      {id_flag.c_str(), "--confirm", "--path=res://main.tscn", "--target=editor",
                                       "--after-frames=12", "--when=_ready", "--detach",
                                       R"(--args={"keys":["ui_accept"]})", "--timeout=5"});
  StdoutCapture capture(capture_path("repro.out"));
  const int code = gda::cli::app::debug_sequence(ctx, "repro", {}, factory(channel));
  const std::string output = capture.finish();
  EXPECT_EQ(code, 0);
  const std::vector<SentRequest> sent = requests(channel);
  ASSERT_EQ(sent.size(), 5u);
  EXPECT_EQ(sent[0].method, "call.start");
  EXPECT_EQ(sent[0].params.at("tool"), "editor_scene_control");
  EXPECT_EQ(sent[0].params.at("action"), "play");
  EXPECT_EQ(sent[0].params.at("path"), "res://main.tscn");
  EXPECT_EQ(sent[0].params.at("confirm"), "true");
  EXPECT_EQ(sent[0].deadline_ms, 5000.0);
  EXPECT_EQ(sent[1].method, "call.start");
  EXPECT_EQ(sent[1].params.at("tool"), "game_input");
  EXPECT_EQ(sent[1].params.at("action"), "sequence");
  EXPECT_EQ(sent[1].params.at("keys"), "[\"ui_accept\"]");
  EXPECT_EQ(sent[1].params.at("confirm"), "true");
  EXPECT_EQ(sent[2].method, "call.start");
  EXPECT_EQ(sent[2].params.at("tool"), "get_game_evidence");
  EXPECT_EQ(sent[2].params.at("action"), "sample");
  EXPECT_EQ(sent[2].params.at("keys"), "[\"ui_accept\"]");
  EXPECT_EQ(sent[3].method, "call.start");
  EXPECT_EQ(sent[3].params.at("tool"), "capture_editor_viewport");
  EXPECT_EQ(sent[3].params.at("target"), "editor");
  EXPECT_EQ(sent[3].params.at("save"), "true");
  EXPECT_EQ(sent[3].params.at("after_frames"), "12");
  EXPECT_EQ(sent[3].params.at("when"), "_ready");
  EXPECT_EQ(sent[4].method, "call.start");
  EXPECT_EQ(sent[4].params.at("tool"), "get_debugger_stream");
  EXPECT_EQ(sent[4].params.at("action"), "errors");
  EXPECT_EQ(sent[4].params.at("limit"), "50");

  const JsonValue envelope = parse_json_text(output);
  const JsonValue* data = envelope.find("data");
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(text_at(*data, "image_path"), "res://shot.png");
  EXPECT_EQ(text_at(*data, "task_id"), "task-play");
  EXPECT_TRUE(bool_at(*data, "detached"));
  EXPECT_EQ(number_at(*data, "new_errors_since_last_call"), 3.0);
  const JsonValue* steps = data->find("steps");
  ASSERT_NE(steps, nullptr);
  ASSERT_EQ(steps->size(), 5u);
  EXPECT_EQ(text_at(steps->items()[0], "name"), "play");
  EXPECT_EQ(text_at(steps->items()[3], "name"), "capture");
  EXPECT_EQ(text_at(steps->items()[3], "request_id"), "");
}

TEST_F(DebugSequenceTest, InspectAddsObjectInfoOnlyWhenPathIsSet) {
  auto channel = std::make_shared<MockChannel>();
  channel->results = {R"({"object":"info"})", R"({"properties":{}})"};
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("debug.inspect");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "--action=node", "--path=/root/Main"});
  StdoutCapture capture(capture_path("inspect.out"));
  const int code = gda::cli::app::debug_sequence(ctx, "inspect", {}, factory(channel));
  const std::string output = capture.finish();
  EXPECT_EQ(code, 0);
  const std::vector<SentRequest> sent = requests(channel);
  ASSERT_EQ(sent.size(), 2u);
  EXPECT_EQ(sent[0].method, "call.start");
  EXPECT_EQ(sent[0].params.at("tool"), "get_debug_info");
  EXPECT_EQ(sent[0].params.at("action"), "node");
  EXPECT_EQ(sent[0].params.at("path"), "/root/Main");
  EXPECT_EQ(sent[1].method, "call.start");
  EXPECT_EQ(sent[1].params.at("tool"), "get_debug_object_info");
  EXPECT_EQ(sent[1].params.at("path"), "/root/Main");
  const JsonValue envelope = parse_json_text(output);
  const JsonValue* data = envelope.find("data");
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(text_at(*data, "action"), "node");
  EXPECT_EQ(text_at(*data, "path"), "/root/Main");
  const JsonValue* steps = data->find("steps");
  ASSERT_NE(steps, nullptr);
  EXPECT_EQ(steps->size(), 2u);
}

TEST_F(DebugSequenceTest, InspectDefaultsToObjectWithoutPath) {
  auto channel = std::make_shared<MockChannel>();
  channel->results = {R"({"object":"info"})"};
  const std::string id_flag = "--id=" + instance_id_;
  CommandContext ctx = context({id_flag.c_str()});
  StdoutCapture capture(capture_path("inspect-plain.out"));
  const int code = gda::cli::app::debug_sequence(ctx, "inspect", {}, factory(channel));
  const std::string output = capture.finish();
  EXPECT_EQ(code, 0);
  const std::vector<SentRequest> sent = requests(channel);
  ASSERT_EQ(sent.size(), 1u);
  EXPECT_EQ(sent[0].method, "call.start");
  EXPECT_EQ(sent[0].params.at("tool"), "get_debug_info");
  EXPECT_EQ(sent[0].params.at("action"), "object");
  EXPECT_EQ(sent[0].params.count("path"), 0u);
  const JsonValue envelope = parse_json_text(output);
  const JsonValue* data = envelope.find("data");
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(text_at(*data, "path"), "");
}

TEST_F(DebugSequenceTest, TraceSendsTraceparentOnlyWhenProvided) {
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("debug.trace");
  ASSERT_NE(command, nullptr);

  auto plain_channel = std::make_shared<MockChannel>();
  plain_channel->results = {R"({"trace_id":"t-9","traceparent":"00-111-222-01","span_id":"222"})"};
  CommandContext plain_ctx = command_context(*command, {id_flag.c_str()});
  StdoutCapture plain_capture(capture_path("trace-plain.out"));
  EXPECT_EQ(gda::cli::app::debug_sequence(plain_ctx, "trace", {}, factory(plain_channel)), 0);
  const std::string plain_output = plain_capture.finish();
  const std::vector<SentRequest> plain = requests(plain_channel);
  ASSERT_EQ(plain.size(), 1u);
  EXPECT_EQ(plain[0].method, "trace.get");
  EXPECT_EQ(plain[0].params.size(), 0u);

  auto given_channel = std::make_shared<MockChannel>();
  given_channel->results = {R"({"trace_id":"t-9","traceparent":"00-111-222-01","span_id":"222","parent_span":"333"})"};
  CommandContext given_ctx = command_context(*command, {id_flag.c_str(), "--traceparent=00-111-222-01"});
  StdoutCapture given_capture(capture_path("trace-given.out"));
  EXPECT_EQ(gda::cli::app::debug_sequence(given_ctx, "trace", {}, factory(given_channel)), 0);
  const std::string given_output = given_capture.finish();
  const std::vector<SentRequest> given = requests(given_channel);
  ASSERT_EQ(given.size(), 1u);
  EXPECT_EQ(given[0].method, "trace.get");
  ASSERT_TRUE(given[0].params.count("traceparent"));
  EXPECT_EQ(given[0].params.at("traceparent"), "00-111-222-01");

  const JsonValue envelope = parse_json_text(given_output);
  const JsonValue* data = envelope.find("data");
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(text_at(*data, "trace_id"), "t-9");
  EXPECT_EQ(text_at(*data, "traceparent"), "00-111-222-01");
  EXPECT_EQ(text_at(*data, "span_id"), "222");
  EXPECT_EQ(text_at(*data, "parent_span"), "333");
  const JsonValue* local = data->find("local_trace");
  ASSERT_NE(local, nullptr);
  EXPECT_EQ(number_at(*local, "calls"), 0.0);
  EXPECT_FALSE(plain_output.empty());
}

TEST_F(DebugSequenceTest, ReportBundlesEvidenceAndWritesTheFile) {
  auto channel = std::make_shared<MockChannel>();
  channel->results = {
      R"({"entries":[{"code":"E1"}]})",
      R"({"entries":[{"line":"x"}]})",
      R"({"running":true})",
      R"({"trace_id":"t-2"})",
  };
  const std::string id_flag = "--id=" + instance_id_;
  const std::string file = gda::cli::platform::path_join(root_, "report.json");
  const std::string file_flag = "--report-file=" + file;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("debug.report");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(
      *command, {id_flag.c_str(), file_flag.c_str(), "--label=incident-7", "--image=shots/a.png"});
  StdoutCapture capture(capture_path("report.out"));
  const int code = gda::cli::app::debug_sequence(ctx, "report", {}, factory(channel));
  const std::string output = capture.finish();
  EXPECT_EQ(code, 0);
  const std::vector<SentRequest> sent = requests(channel);
  ASSERT_EQ(sent.size(), 4u);
  EXPECT_EQ(sent[0].method, "call.start");
  EXPECT_EQ(sent[0].params.at("tool"), "get_debugger_stream");
  EXPECT_EQ(sent[0].params.at("action"), "errors");
  EXPECT_EQ(sent[0].params.at("limit"), "100");
  EXPECT_EQ(sent[1].method, "call.start");
  EXPECT_EQ(sent[1].params.at("tool"), "get_game_log_entries");
  EXPECT_EQ(sent[1].params.at("limit"), "100");
  EXPECT_EQ(sent[2].method, "call.start");
  EXPECT_EQ(sent[2].params.at("tool"), "game_monitor");
  EXPECT_EQ(sent[2].params.at("action"), "status");
  EXPECT_EQ(sent[3].method, "trace.get");
  EXPECT_EQ(sent[3].params.size(), 0u);

  const JsonValue envelope = parse_json_text(output);
  const JsonValue* data = envelope.find("data");
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(text_at(*data, "label"), "incident-7");
  EXPECT_EQ(text_at(*data, "trace_id"), "t-2");
  EXPECT_EQ(text_at(*data, "image_path"), "shots/a.png");
  const JsonValue* errors = data->find("errors");
  ASSERT_NE(errors, nullptr);
  EXPECT_EQ(errors->size(), 1u);
  const JsonValue* log_entries = data->find("log_entries");
  ASSERT_NE(log_entries, nullptr);
  EXPECT_EQ(log_entries->size(), 1u);
  const JsonValue* steps = data->find("steps");
  ASSERT_NE(steps, nullptr);
  EXPECT_EQ(steps->size(), 3u);

  std::string written;
  std::string read_error;
  ASSERT_TRUE(gda::cli::platform::fs_read_file(file, written, read_error)) << read_error;
  const JsonValue report = parse_json_text(written);
  ASSERT_TRUE(report.is_object());
  EXPECT_EQ(text_at(report, "label"), "incident-7");
  EXPECT_EQ(text_at(report, "image_path"), "shots/a.png");
  ASSERT_NE(report.find("steps"), nullptr);
  EXPECT_EQ(report.find("steps")->size(), 3u);
}

TEST_F(DebugSequenceTest, ReportImageWithoutPngSuffixGetsOne) {
  auto channel = std::make_shared<MockChannel>();
  channel->results = {R"({})", R"({})", R"({})", R"({})"};
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("debug.report");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "--image=shots/evidence"});
  StdoutCapture capture(capture_path("report-image.out"));
  EXPECT_EQ(gda::cli::app::debug_sequence(ctx, "report", {}, factory(channel)), 0);
  const std::string output = capture.finish();
  const JsonValue envelope = parse_json_text(output);
  const JsonValue* data = envelope.find("data");
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(text_at(*data, "image_path"), "shots/evidence.png");
}
