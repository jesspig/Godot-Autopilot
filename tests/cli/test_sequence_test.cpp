#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

#include "app/commands/context.hpp"
#include "app/commands/test_sequences.hpp"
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

using Params = std::map<std::string, std::string>;
using Responder = std::function<std::string(const std::string&, const Params&)>;

struct SentRequest {
  std::string method;
  Params params;
};

std::string quote_json(const std::string& text) {
  std::string out = "\"";
  for (const char ch : text) {
    if (ch == '"' || ch == '\\') out.push_back('\\');
    out.push_back(ch);
  }
  out.push_back('"');
  return out;
}

double number_at(const JsonValue& value, const char* key) {
  const JsonValue* field = value.find(key);
  if (field == nullptr || !field->is_number()) return -1.0;
  return field->as_number();
}

std::string string_at(const JsonValue& value, const char* key) {
  const JsonValue* field = value.find(key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

class MockChannel : public Channel {
 public:
  explicit MockChannel(Responder responder) : responder_(std::move(responder)) {}

  std::vector<SentRequest> requests;
  std::vector<std::string> writes;
  std::vector<std::string> pending;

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
    const JsonValue* method = parsed.find("method");
    const JsonValue* id = parsed.find("id");
    if (method == nullptr || !method->is_string() || id == nullptr || !id->is_string()) return true;
    SentRequest request;
    request.method = method->as_string();
    const JsonValue* params = parsed.find("params");
    if (params != nullptr && params->is_array()) {
      for (const JsonValue& item : params->items()) {
        const JsonValue* key = item.find("key");
        const JsonValue* value = item.find("value");
        if (key == nullptr || !key->is_string() || value == nullptr) continue;
        request.params[key->as_string()] = value->is_string() ? value->as_string() : value->dump_compact();
      }
    }
    requests.push_back(request);
    std::string result = responder_ ? responder_(request.method, request.params) : std::string();
    if (result.empty()) result = "{}";
    pending.push_back(gda::cli::services::session::encode_frame(
        "{\"v\":1,\"kind\":\"response\",\"id\":\"r-" + id->as_string() +
        "\",\"status\":\"ok\",\"error\":0,\"error_message\":\"\",\"params\":[{\"key\":\"result\",\"value\":" +
        quote_json(result) + "}]}"));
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

 private:
  Responder responder_;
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
  explicit StdoutCapture(std::string path) : path_(std::move(path)) {
    file_ = std::fopen(path_.c_str(), "wb");
    if (file_ == nullptr) return;
#if defined(_WIN32)
    saved_ = _dup(_fileno(stdout));
    _dup2(_fileno(file_), _fileno(stdout));
#else
    saved_ = dup(fileno(stdout));
    dup2(fileno(file_), fileno(stdout));
#endif
  }

  StdoutCapture(const StdoutCapture&) = delete;
  StdoutCapture& operator=(const StdoutCapture&) = delete;

  ~StdoutCapture() {
    if (file_ != nullptr) release();
  }

  std::string release() {
    if (file_ == nullptr) return std::string();
    std::fflush(stdout);
#if defined(_WIN32)
    if (saved_ >= 0) {
      _dup2(saved_, _fileno(stdout));
      _close(saved_);
    }
#else
    if (saved_ >= 0) {
      dup2(saved_, fileno(stdout));
      close(saved_);
    }
#endif
    std::fclose(file_);
    file_ = nullptr;
    saved_ = -1;
    std::string text;
    std::string error;
    gda::cli::platform::fs_read_file(path_, text, error);
    return text;
  }

 private:
  std::string path_;
  std::FILE* file_ = nullptr;
  int saved_ = -1;
};

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_join(current, "gda_test_tmp");
}

class TestSequenceTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = gda::cli::platform::path_join(
        temp_root(), "gda-sequences-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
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
    ASSERT_TRUE(
        gda::cli::platform::fs_write_file(gda::cli::platform::path_join(instances, "a.json"), record, error))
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

  ChannelFactory factory(std::shared_ptr<MockChannel> channel) {
    return [channel](const gda::cli::services::session::Endpoint&, int, std::string&) {
      return std::unique_ptr<Channel>(new ForwardChannel(channel));
    };
  }

  std::string root_;
  std::string project_;
  std::string instance_id_;
  gda::cli::spec::OptionsView options_;
};

const char* kCallStart = "call.start";

std::string invocation(const std::string& payload, const std::string& task_id) {
  return "{\"status\":\"ok\",\"payload\":" + payload +
         ",\"artifact_id\":\"artifact-1\",\"digest\":\"digest-1\",\"bytes\":16,\"task_id\":\"" + task_id + "\"}";
}

const char* kReportPayload =
    R"({"summary":{"total":3,"passed":1,"failed":1,"skipped":1},"cases":[{"name":"passes","status":"pass","duration_ms":3},{"name":"fails \"quoted\"","status":"fail","message":"expected <a> & b","duration_ms":4},{"name":"skips","status":"skip","message":"no fixture","duration_ms":0}],"coverage":{"lines":0.75,"branches":0.5}})";

}  // namespace

TEST_F(TestSequenceTest, RunSendsMergedPayloadAndWritesJUnit) {
  auto channel = std::make_shared<MockChannel>(
      [](const std::string& method, const Params&) -> std::string {
        if (method == "call.start") return invocation(kReportPayload, "");
        return std::string();
      });
  const std::string id_flag = "--id=" + instance_id_;
  const std::string junit = gda::cli::platform::path_join(root_, "report.xml");
  const std::string junit_flag = "--junit=" + junit;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("test.run");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), junit_flag.c_str(), "--label=smoke",
                                                 "--coverage", "--shard=0/2", "--retries=1", "--timeout=5",
                                                 "--args={\"suite\":\"payload-suite\",\"changed_only\":true}"});
  StdoutCapture capture(gda::cli::platform::path_join(root_, "stdout-run.json"));
  const int code = gda::cli::app::test_sequence(ctx, "run", {}, factory(channel));
  const std::string output = capture.release();
  EXPECT_EQ(code, 1);
  ASSERT_EQ(channel->requests.size(), 1u);
  EXPECT_EQ(channel->requests[0].method, kCallStart);
  const Params& params = channel->requests[0].params;
  EXPECT_EQ(params.count("tool"), 1u);
  EXPECT_EQ(params.at("tool"), "run_gdscript_tests");
  EXPECT_EQ(params.at("suite"), "payload-suite");
  EXPECT_EQ(params.at("changed_only"), "true");
  EXPECT_EQ(params.at("label"), "smoke");
  EXPECT_EQ(params.at("shard_index"), "0");
  EXPECT_EQ(params.at("shard_count"), "2");
  EXPECT_EQ(params.at("retries"), "1");
  EXPECT_EQ(params.at("timeout_ms"), "5000");
  EXPECT_EQ(params.count("junit"), 0u);
  EXPECT_EQ(params.count("confirm"), 0u);

  JsonValue parsed;
  std::string error;
  ASSERT_TRUE(gda::cli::model::parse_json(output, parsed, error)) << error;
  EXPECT_EQ(string_at(parsed, "command"), "test.run");
  const JsonValue* envelope_ok = parsed.find("ok");
  ASSERT_NE(envelope_ok, nullptr);
  ASSERT_TRUE(envelope_ok->is_boolean());
  EXPECT_FALSE(envelope_ok->as_boolean());
  const JsonValue* data = parsed.find("data");
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(string_at(*data, "junit_path"), junit);
  EXPECT_EQ(string_at(*data, "task_id"), "");
  const JsonValue* summary = data->find("summary");
  ASSERT_NE(summary, nullptr);
  EXPECT_EQ(number_at(*summary, "total"), 3.0);
  EXPECT_EQ(number_at(*summary, "passed"), 1.0);
  EXPECT_EQ(number_at(*summary, "failed"), 1.0);
  EXPECT_EQ(number_at(*summary, "skipped"), 1.0);
  const JsonValue* cases = summary->find("cases");
  ASSERT_NE(cases, nullptr);
  ASSERT_EQ(cases->size(), 3u);
  EXPECT_EQ(string_at(cases->items()[1], "name"), "fails \"quoted\"");
  const JsonValue* coverage = data->find("coverage");
  ASSERT_NE(coverage, nullptr);
  EXPECT_EQ(number_at(*coverage, "lines"), 0.75);
  EXPECT_EQ(number_at(*coverage, "branches"), 0.5);

  std::string xml;
  std::string read_error;
  ASSERT_TRUE(gda::cli::platform::fs_read_file(junit, xml, read_error)) << read_error;
  EXPECT_NE(xml.find("<testsuite name=\"smoke\" tests=\"3\" failures=\"1\" skipped=\"1\" errors=\"0\">"),
            std::string::npos);
  EXPECT_NE(xml.find("<testcase name=\"passes\" classname=\"smoke\" time=\"0.003\"/>"), std::string::npos);
  EXPECT_NE(xml.find("name=\"fails &quot;quoted&quot;\""), std::string::npos);
  EXPECT_NE(xml.find("<failure message=\"expected &lt;a&gt; &amp; b\"/>"), std::string::npos);
  EXPECT_NE(xml.find("<skipped message=\"no fixture\"/>"), std::string::npos);
}

TEST_F(TestSequenceTest, RunPollsTaskUntilTerminal) {
  auto polls = std::make_shared<int>(0);
  auto channel = std::make_shared<MockChannel>(
      [polls](const std::string& method, const Params&) -> std::string {
        if (method == "call.start") {
          return std::string(
              "{\"task_id\":\"task-9\",\"instance_id\":\"p1\",\"generation\":0,\"state\":\"running\"}");
        }
        if (method == "task.get") {
          *polls += 1;
          if (*polls == 1) {
            return std::string("{\"task_id\":\"task-9\",\"state\":\"running\",\"progress\":40,\"error\":0}");
          }
          return std::string(
              "{\"task_id\":\"task-9\",\"state\":\"succeeded\",\"progress\":100,\"error\":0,\"result\":"
              "{\"summary\":{\"total\":1,\"passed\":1,\"failed\":0,\"skipped\":0},"
              "\"cases\":[{\"name\":\"only\",\"status\":\"pass\",\"duration_ms\":2}]}}");
        }
        return std::string();
      });
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("test.run");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str()});
  StdoutCapture capture(gda::cli::platform::path_join(root_, "stdout-poll.json"));
  const int code = gda::cli::app::test_sequence(ctx, "run", {}, factory(channel));
  const std::string output = capture.release();
  EXPECT_EQ(code, 0);
  ASSERT_EQ(*polls, 2);
  ASSERT_EQ(channel->requests.size(), 3u);
  EXPECT_EQ(channel->requests[0].method, kCallStart);
  EXPECT_EQ(channel->requests[0].params.at("tool"), "run_gdscript_tests");
  EXPECT_EQ(channel->requests[1].method, "task.get");
  EXPECT_EQ(channel->requests[1].params.at("task_id"), "task-9");
  EXPECT_EQ(channel->requests[1].params.at("generation"), "0");
  EXPECT_EQ(channel->requests[2].method, "task.get");

  JsonValue parsed;
  std::string error;
  ASSERT_TRUE(gda::cli::model::parse_json(output, parsed, error)) << error;
  const JsonValue* data = parsed.find("data");
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(string_at(*data, "task_id"), "task-9");
  EXPECT_EQ(string_at(*data, "state"), "succeeded");
  const JsonValue* summary = data->find("summary");
  ASSERT_NE(summary, nullptr);
  EXPECT_EQ(number_at(*summary, "passed"), 1.0);
  EXPECT_EQ(number_at(*summary, "failed"), 0.0);
}

TEST_F(TestSequenceTest, ScriptSendsTestsMemberOrInlineSource) {
  auto channel = std::make_shared<MockChannel>(
      [](const std::string& method, const Params&) -> std::string {
        if (method == "call.start") return invocation("{}", "");
        return std::string();
      });
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("test.script");
  ASSERT_NE(command, nullptr);
  CommandContext ctx =
      command_context(*command, {id_flag.c_str(), "--args={\"tests\":{\"cases\":[{\"name\":\"x\"}]},\"label\":\"ignored\"}",
                                 "--label=unit", "--changed"});
  EXPECT_EQ(gda::cli::app::test_sequence(ctx, "script", {}, factory(channel)), 0);
  ASSERT_EQ(channel->requests.size(), 1u);
  EXPECT_EQ(channel->requests[0].method, kCallStart);
  EXPECT_EQ(channel->requests[0].params.at("tool"), "run_gdscript_tests");
  EXPECT_EQ(channel->requests[0].params.at("tests"), "{\"cases\":[{\"name\":\"x\"}]}");
  EXPECT_EQ(channel->requests[0].params.at("label"), "unit");
  EXPECT_EQ(channel->requests[0].params.at("changed_only"), "true");

  auto source_channel = std::make_shared<MockChannel>(
      [](const std::string& method, const Params&) -> std::string {
        if (method == "call.start") return invocation("{}", "");
        return std::string();
      });
  CommandContext source_ctx = command_context(
      *command, {id_flag.c_str(), "--source={\"cases\":[{\"name\":\"inline\",\"status\":\"pass\"}]}"});
  EXPECT_EQ(gda::cli::app::test_sequence(source_ctx, "script", {}, factory(source_channel)), 0);
  ASSERT_EQ(source_channel->requests.size(), 1u);
  EXPECT_EQ(source_channel->requests[0].params.at("tests"),
            "{\"cases\":[{\"name\":\"inline\",\"status\":\"pass\"}]}");
}

TEST_F(TestSequenceTest, ScenarioSendsGameInputThenDebuggerStream) {
  auto channel = std::make_shared<MockChannel>(
      [](const std::string& method, const Params& params) -> std::string {
        if (method != "call.start") return std::string();
        const auto tool = params.find("tool");
        if (tool != params.end() && tool->second == "game_input") {
          return invocation("{\"events\":[]}", "");
        }
        if (tool != params.end() && tool->second == "get_debugger_stream") {
          return invocation("{\"entries\":[{\"level\":\"error\",\"message\":\"boom\"}],"
                            "\"new_errors_since_last_call\":1}",
                            "");
        }
        return std::string();
      });
  const std::string id_flag = "--id=" + instance_id_;
  const std::string junit = gda::cli::platform::path_join(root_, "scenario.xml");
  const std::string junit_flag = "--junit=" + junit;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("test.scenario");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "--confirm", "--label=smoke", "--retries=2",
                                                 "--timeout=10", junit_flag.c_str(),
                                                 "--args={\"events\":[{\"type\":\"key\"}]}"});
  StdoutCapture capture(gda::cli::platform::path_join(root_, "stdout-scenario.json"));
  const int code = gda::cli::app::test_sequence(ctx, "scenario", {}, factory(channel));
  const std::string output = capture.release();
  EXPECT_EQ(code, 0);
  ASSERT_EQ(channel->requests.size(), 2u);
  EXPECT_EQ(channel->requests[0].method, kCallStart);
  const Params& input = channel->requests[0].params;
  EXPECT_EQ(input.at("tool"), "game_input");
  EXPECT_EQ(input.at("action"), "sequence");
  EXPECT_EQ(input.at("events"), "[{\"type\":\"key\"}]");
  EXPECT_EQ(input.at("label"), "smoke");
  EXPECT_EQ(input.at("retries"), "2");
  EXPECT_EQ(input.at("timeout_ms"), "10000");
  EXPECT_EQ(input.at("confirm"), "true");
  const Params& errors = channel->requests[1].params;
  EXPECT_EQ(errors.at("tool"), "get_debugger_stream");
  EXPECT_EQ(errors.at("action"), "errors");
  EXPECT_EQ(errors.at("limit"), "50");
  EXPECT_EQ(errors.count("confirm"), 0u);

  JsonValue parsed;
  std::string error;
  ASSERT_TRUE(gda::cli::model::parse_json(output, parsed, error)) << error;
  const JsonValue* data = parsed.find("data");
  ASSERT_NE(data, nullptr);
  const JsonValue* summary = data->find("summary");
  ASSERT_NE(summary, nullptr);
  EXPECT_EQ(number_at(*summary, "total"), 1.0);
  EXPECT_EQ(number_at(*summary, "passed"), 1.0);
  EXPECT_EQ(number_at(*summary, "failed"), 0.0);
  const JsonValue* cases = summary->find("cases");
  ASSERT_NE(cases, nullptr);
  ASSERT_EQ(cases->size(), 1u);
  EXPECT_EQ(string_at(cases->items()[0], "name"), "smoke");
  EXPECT_EQ(string_at(cases->items()[0], "status"), "pass");
  std::string xml;
  std::string read_error;
  ASSERT_TRUE(gda::cli::platform::fs_read_file(junit, xml, read_error)) << read_error;
  EXPECT_NE(xml.find("<testsuite name=\"smoke\" tests=\"1\" failures=\"0\" skipped=\"0\" errors=\"0\">"),
            std::string::npos);
  EXPECT_NE(xml.find("<testcase name=\"smoke\" classname=\"smoke\" time=\"0.000\"/>"), std::string::npos);
}

TEST_F(TestSequenceTest, ScenarioRefusesWithoutConfirmationAndSendsNothing) {
  auto channel = std::make_shared<MockChannel>(
      [](const std::string&, const Params&) -> std::string { return std::string(); });
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("test.scenario");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "--args={\"events\":[]}"});
  StdoutCapture capture(gda::cli::platform::path_join(root_, "stdout-confirm.json"));
  const int code = gda::cli::app::test_sequence(ctx, "scenario", {}, factory(channel));
  const std::string output = capture.release();
  EXPECT_EQ(code, 4);
  EXPECT_TRUE(channel->writes.empty());
  JsonValue parsed;
  std::string error;
  ASSERT_TRUE(gda::cli::model::parse_json(output, parsed, error)) << error;
  const JsonValue* envelope_ok = parsed.find("ok");
  ASSERT_NE(envelope_ok, nullptr);
  ASSERT_TRUE(envelope_ok->is_boolean());
  EXPECT_FALSE(envelope_ok->as_boolean());
  const JsonValue* failure = parsed.find("error");
  ASSERT_NE(failure, nullptr);
  EXPECT_EQ(string_at(*failure, "code"), "CONFIRMATION_REQUIRED");
  EXPECT_EQ(string_at(*failure, "tool"), "game_input");
  EXPECT_EQ(string_at(*failure, "risk"), "high");
  EXPECT_NE(string_at(*failure, "args").find("sequence"), std::string::npos);
}

TEST_F(TestSequenceTest, WatchDetachReturnsAfterFirstTaskPayload) {
  auto channel = std::make_shared<MockChannel>(
      [](const std::string& method, const Params& params) -> std::string {
        if (method != "call.start") return std::string();
        const auto tool = params.find("tool");
        if (tool != params.end() && tool->second == "get_game_state") {
          return invocation(
              "{\"summary\":{\"total\":1,\"passed\":1,\"failed\":0,\"skipped\":0},"
              "\"cases\":[{\"name\":\"watch-case\",\"status\":\"pass\",\"duration_ms\":1}]}",
              "watch-1");
        }
        return std::string();
      });
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("test.watch");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "--detach", "--timeout=5", "--interval=1"});
  StdoutCapture capture(gda::cli::platform::path_join(root_, "stdout-watch.json"));
  const int code = gda::cli::app::test_sequence(ctx, "watch", {}, factory(channel));
  const std::string output = capture.release();
  EXPECT_EQ(code, 0);
  ASSERT_EQ(channel->requests.size(), 1u);
  EXPECT_EQ(channel->requests[0].method, kCallStart);
  EXPECT_EQ(channel->requests[0].params.at("tool"), "get_game_state");
  EXPECT_EQ(channel->requests[0].params.at("action"), "status");
  JsonValue parsed;
  std::string error;
  ASSERT_TRUE(gda::cli::model::parse_json(output, parsed, error)) << error;
  const JsonValue* data = parsed.find("data");
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(number_at(*data, "rounds"), 1.0);
  EXPECT_EQ(string_at(*data, "task_id"), "watch-1");
  const JsonValue* detached = data->find("detached");
  ASSERT_NE(detached, nullptr);
  EXPECT_TRUE(detached->as_boolean());
  const JsonValue* summary = data->find("summary");
  ASSERT_NE(summary, nullptr);
  const JsonValue* cases = summary->find("cases");
  ASSERT_NE(cases, nullptr);
  ASSERT_EQ(cases->size(), 1u);
  EXPECT_EQ(string_at(cases->items()[0], "name"), "watch-case");
}

TEST_F(TestSequenceTest, StatusQueriesRunIdOnce) {
  auto channel = std::make_shared<MockChannel>(
      [](const std::string& method, const Params&) -> std::string {
        if (method == "call.start") return invocation("{\"running\":false,\"total\":2}", "");
        return std::string();
      });
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("test.status");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "run-7"});
  StdoutCapture capture(gda::cli::platform::path_join(root_, "stdout-status.json"));
  const int code = gda::cli::app::test_sequence(ctx, "status", {"run-7"}, factory(channel));
  const std::string output = capture.release();
  EXPECT_EQ(code, 0);
  ASSERT_EQ(channel->requests.size(), 1u);
  EXPECT_EQ(channel->requests[0].method, kCallStart);
  EXPECT_EQ(channel->requests[0].params.at("tool"), "run_gdscript_tests");
  EXPECT_EQ(channel->requests[0].params.at("action"), "status");
  EXPECT_EQ(channel->requests[0].params.at("task_id"), "run-7");
  JsonValue parsed;
  std::string error;
  ASSERT_TRUE(gda::cli::model::parse_json(output, parsed, error)) << error;
  const JsonValue* data = parsed.find("data");
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(string_at(*data, "task_id"), "run-7");
  const JsonValue* result = data->find("result");
  ASSERT_NE(result, nullptr);
  const JsonValue* running = result->find("running");
  ASSERT_NE(running, nullptr);
  ASSERT_TRUE(running->is_boolean());
  EXPECT_FALSE(running->as_boolean());
  EXPECT_EQ(number_at(*result, "total"), 2.0);

  auto empty_channel = std::make_shared<MockChannel>(
      [](const std::string&, const Params&) -> std::string { return std::string(); });
  CommandContext empty_ctx = context({id_flag.c_str()});
  EXPECT_EQ(gda::cli::app::test_sequence(empty_ctx, "status", {}, factory(empty_channel)), 3);
  EXPECT_TRUE(empty_channel->writes.empty());
}

TEST_F(TestSequenceTest, InvalidShardAndSourceAreUsageErrors) {
  auto channel = std::make_shared<MockChannel>(
      [](const std::string&, const Params&) -> std::string { return std::string(); });
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* run_command = gda::cli::spec::find_command("test.run");
  ASSERT_NE(run_command, nullptr);
  CommandContext shard_ctx = command_context(*run_command, {id_flag.c_str(), "--shard=2/2"});
  EXPECT_EQ(gda::cli::app::test_sequence(shard_ctx, "run", {}, factory(channel)), 3);
  EXPECT_TRUE(channel->writes.empty());

  auto script_channel = std::make_shared<MockChannel>(
      [](const std::string&, const Params&) -> std::string { return std::string(); });
  const gda::cli::spec::CommandSpec* script_command = gda::cli::spec::find_command("test.script");
  ASSERT_NE(script_command, nullptr);
  CommandContext source_ctx = command_context(*script_command, {id_flag.c_str(), "--source={not-json"});
  EXPECT_EQ(gda::cli::app::test_sequence(source_ctx, "script", {}, factory(script_channel)), 3);
  EXPECT_TRUE(script_channel->writes.empty());

  auto unknown_channel = std::make_shared<MockChannel>(
      [](const std::string&, const Params&) -> std::string { return std::string(); });
  CommandContext unknown_ctx = context({id_flag.c_str()});
  EXPECT_EQ(gda::cli::app::test_sequence(unknown_ctx, "bogus", {}, factory(unknown_channel)), 3);
  EXPECT_TRUE(unknown_channel->writes.empty());
}
