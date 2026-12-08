#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "app/commands/context.hpp"
#include "app/commands/job_sequences.hpp"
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

struct Reply {
  int error = 0;
  std::string error_message;
  std::string result = "{}";
};

class MockChannel : public Channel {
 public:
  std::map<std::string, std::vector<Reply>> replies;
  std::vector<std::string> writes;
  std::vector<std::string> pending;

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
    const JsonValue* method = parsed.find("method");
    const std::string method_name = method != nullptr && method->is_string() ? method->as_string() : std::string();
    Reply reply;
    std::vector<Reply>& queue = replies[method_name];
    if (!queue.empty()) {
      reply = queue.front();
      if (queue.size() > 1) queue.erase(queue.begin());
    }
    const std::string request_id = id != nullptr && id->is_string() ? id->as_string() : std::string();
    std::string frame = "{\"v\":1,\"kind\":\"response\",\"id\":";
    frame += JsonValue::string("r-" + request_id).dump_compact();
    frame += ",\"method\":";
    frame += JsonValue::string(method_name).dump_compact();
    if (reply.error != 0) {
      frame += ",\"status\":\"error\",\"error\":";
      frame += std::to_string(reply.error);
      frame += ",\"error_message\":";
      frame += JsonValue::string(reply.error_message).dump_compact();
    } else {
      frame += ",\"status\":\"ok\",\"params\":[{\"key\":\"result\",\"value\":";
      frame += JsonValue::string(reply.result).dump_compact();
      frame += "}]";
    }
    frame += "}";
    pending.push_back(gda::cli::services::session::encode_frame(frame));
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

struct SentRequest {
  std::string method;
  std::map<std::string, std::string> params;
  bool found = false;
};

std::vector<SentRequest> sent_requests(const std::shared_ptr<MockChannel>& channel) {
  std::vector<SentRequest> requests;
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
    request.found = true;
    requests.push_back(request);
  }
  return requests;
}

SentRequest last_request(const std::shared_ptr<MockChannel>& channel) {
  const std::vector<SentRequest> requests = sent_requests(channel);
  return requests.empty() ? SentRequest() : requests.back();
}

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_join(current, "gda_test_tmp");
}

std::string task_json(const std::string& task_id, const std::string& instance_id, int generation,
                      const std::string& state, const std::string& cancel_stage, double progress,
                      const std::string& result_text) {
  std::string text = "{\"task_id\":";
  text += JsonValue::string(task_id).dump_compact();
  text += ",\"instance_id\":";
  text += JsonValue::string(instance_id).dump_compact();
  text += ",\"generation\":";
  text += std::to_string(generation);
  text += ",\"state\":";
  text += JsonValue::string(state).dump_compact();
  text += ",\"cancel_stage\":";
  text += JsonValue::string(cancel_stage).dump_compact();
  text += ",\"progress\":";
  text += std::to_string(progress);
  text += ",\"progress_message\":\"working\"";
  text += ",\"result\":";
  text += result_text;
  text += ",\"error_symbol\":\"\",\"error_message\":\"\"}";
  return text;
}

const JsonValue* member_at(const JsonValue* value, const char* key) {
  if (value == nullptr || !value->is_object()) return nullptr;
  return value->find(key);
}

std::string string_at(const JsonValue* value, const char* key) {
  const JsonValue* field = member_at(value, key);
  return field != nullptr && field->is_string() ? field->as_string() : std::string();
}

double number_at(const JsonValue* value, const char* key) {
  const JsonValue* field = member_at(value, key);
  return field != nullptr && field->is_number() ? field->as_number() : -1.0;
}

bool bool_at(const JsonValue* value, const char* key) {
  const JsonValue* field = member_at(value, key);
  return field != nullptr && field->is_boolean() && field->as_boolean();
}

const JsonValue* array_at(const JsonValue* value, const char* key) {
  const JsonValue* field = member_at(value, key);
  return field != nullptr && field->is_array() ? field : nullptr;
}

JsonValue parse_envelope(const std::string& text) {
  JsonValue parsed;
  std::string error;
  if (!gda::cli::model::parse_json(text, parsed, error)) return JsonValue();
  return parsed;
}

class JobSequenceTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = gda::cli::platform::path_join(
        temp_root(), "gda-job-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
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

  std::string cli_home() const { return gda::cli::platform::path_join(root_, "cli"); }

  std::string jobs_file() const { return gda::cli::platform::path_join(cli_home(), "jobs.json"); }

  void write_jobs_store(const std::string& text) {
    std::string error;
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(cli_home(), error)) << error;
    ASSERT_TRUE(gda::cli::platform::fs_write_file(jobs_file(), text, error)) << error;
  }

  std::string read_jobs_store() const {
    std::string text;
    std::string error;
    if (!gda::cli::platform::fs_read_file(jobs_file(), text, error)) return std::string();
    return text;
  }

  JsonValue stored_record(const std::string& task_id) const {
    const std::string text = read_jobs_store();
    JsonValue parsed;
    std::string error;
    if (!gda::cli::model::parse_json(text, parsed, error)) return JsonValue();
    if (!parsed.is_object()) return JsonValue();
    for (const JsonValue::Member& member : parsed.members()) {
      if (!member.second.is_object()) continue;
      const JsonValue* id = member.second.find("task_id");
      if (id != nullptr && id->is_string() && id->as_string() == task_id) return member.second;
    }
    return JsonValue();
  }

  std::string store_json(const std::string& task_id, const std::string& instance_id, int generation,
                         const std::string& state) const {
    std::string text = "{";
    text += JsonValue::string(instance_id + ":" + std::to_string(generation) + ":" + task_id).dump_compact();
    text += ":{";
    text += "\"task_id\":" + JsonValue::string(task_id).dump_compact();
    text += ",\"instance_id\":" + JsonValue::string(instance_id).dump_compact();
    text += ",\"generation\":" + std::to_string(generation);
    text += ",\"state\":" + JsonValue::string(state).dump_compact();
    text += ",\"cancel_stage\":\"\",\"progress\":1,\"progress_message\":\"done\",\"result\":null";
    text += ",\"error_symbol\":\"\",\"error_message\":\"\"";
    text += ",\"command\":\"job.status\",\"started_at\":\"2026-01-01T00:00:00.000Z\"";
    text += ",\"updated_at\":\"2026-01-01T00:00:01.000Z\",\"terminal\":false}}";
    return text;
  }

  CommandContext command_context(const gda::cli::spec::CommandSpec& command,
                                std::initializer_list<const char*> argv) {
    std::vector<std::string> args;
    for (const char* item : argv) args.push_back(item);
    gda::cli::spec::ParseFailure failure;
    EXPECT_TRUE(gda::cli::spec::parse_options(command, args, options_, failure)) << failure.message;
    return make_context();
  }

  CommandContext make_context() {
    CommandContext context;
    context.options = &options_;
    context.cwd = project_;
    context.plugin_root = root_;
    context.cli_home = cli_home();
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

}  // namespace

TEST_F(JobSequenceTest, JobListSendsTaskListAndPersistsEveryTask) {
  auto channel = std::make_shared<MockChannel>();
  Reply listed;
  listed.result = std::string(R"({"tasks":[)") +
                  task_json("t-1", instance_id_, 0, "running", "", 0.5, R"({"ok":1})") + "]}";
  channel->replies["task.list"].push_back(listed);
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("job.list");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str()});
  testing::internal::CaptureStdout();
  const int code = gda::cli::app::job_sequence(ctx, "list", {}, factory(channel));
  const std::string out = testing::internal::GetCapturedStdout();
  EXPECT_EQ(code, 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.method, "task.list");
  ASSERT_EQ(request.params.size(), 1u);
  ASSERT_EQ(request.params.count("generation"), 1u);
  EXPECT_EQ(request.params.at("generation"), "0");
  const JsonValue envelope = parse_envelope(out);
  ASSERT_TRUE(envelope.is_object());
  EXPECT_TRUE(bool_at(&envelope, "ok"));
  EXPECT_EQ(string_at(&envelope, "command"), "job.list");
  const JsonValue* data = member_at(&envelope, "data");
  EXPECT_EQ(string_at(data, "instance_id"), instance_id_);
  EXPECT_EQ(number_at(data, "generation"), 0.0);
  EXPECT_EQ(number_at(data, "count"), 1.0);
  const JsonValue* jobs = array_at(data, "jobs");
  ASSERT_NE(jobs, nullptr);
  ASSERT_EQ(jobs->size(), 1u);
  EXPECT_EQ(string_at(&jobs->items()[0], "task_id"), "t-1");
  EXPECT_EQ(string_at(&jobs->items()[0], "state"), "running");
  EXPECT_EQ(number_at(&jobs->items()[0], "progress"), 0.5);
  EXPECT_EQ(number_at(member_at(&jobs->items()[0], "result"), "ok"), 1.0);
  EXPECT_EQ(data->find("tasks"), nullptr);
  const JsonValue record = stored_record("t-1");
  ASSERT_TRUE(record.is_object());
  EXPECT_EQ(string_at(&record, "instance_id"), instance_id_);
  EXPECT_EQ(number_at(&record, "generation"), 0.0);
  EXPECT_EQ(string_at(&record, "state"), "running");
  EXPECT_EQ(string_at(&record, "command"), "job.list");
}

TEST_F(JobSequenceTest, JobListMergesStoredRecordsWhenTheNativeListFails) {
  write_jobs_store(store_json("t-9", instance_id_, 0, "succeeded"));
  auto channel = std::make_shared<MockChannel>();
  Reply failure;
  failure.error = 14;
  failure.error_message = "task service offline";
  channel->replies["task.list"].push_back(failure);
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("job.list");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str()});
  testing::internal::CaptureStdout();
  const int code = gda::cli::app::job_sequence(ctx, "list", {}, factory(channel));
  const std::string out = testing::internal::GetCapturedStdout();
  EXPECT_EQ(code, 0);
  const JsonValue envelope = parse_envelope(out);
  EXPECT_TRUE(bool_at(&envelope, "ok"));
  const JsonValue* data = member_at(&envelope, "data");
  EXPECT_EQ(number_at(data, "count"), 1.0);
  const JsonValue* jobs = array_at(data, "jobs");
  ASSERT_NE(jobs, nullptr);
  ASSERT_EQ(jobs->size(), 1u);
  EXPECT_EQ(string_at(&jobs->items()[0], "task_id"), "t-9");
  EXPECT_EQ(string_at(&jobs->items()[0], "state"), "succeeded");
  EXPECT_EQ(string_at(&jobs->items()[0], "instance_id"), instance_id_);
}

TEST_F(JobSequenceTest, JobStatusSendsTaskGetAndEmitsTheTaskPayload) {
  auto channel = std::make_shared<MockChannel>();
  Reply fetched;
  fetched.result = task_json("t-1", instance_id_, 0, "running", "", 0.25, R"({"ok":1})");
  channel->replies["task.get"].push_back(fetched);
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("job.status");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "t-1"});
  testing::internal::CaptureStdout();
  const int code = gda::cli::app::job_sequence(ctx, "status", {"t-1"}, factory(channel));
  const std::string out = testing::internal::GetCapturedStdout();
  EXPECT_EQ(code, 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.method, "task.get");
  ASSERT_EQ(request.params.size(), 2u);
  EXPECT_EQ(request.params.at("task_id"), "t-1");
  EXPECT_EQ(request.params.at("generation"), "0");
  const JsonValue envelope = parse_envelope(out);
  EXPECT_EQ(string_at(&envelope, "command"), "job.status");
  const JsonValue* data = member_at(&envelope, "data");
  EXPECT_EQ(string_at(data, "task_id"), "t-1");
  EXPECT_EQ(string_at(data, "instance_id"), instance_id_);
  EXPECT_EQ(number_at(data, "generation"), 0.0);
  EXPECT_EQ(string_at(data, "state"), "running");
  EXPECT_EQ(string_at(data, "cancel_stage"), "");
  EXPECT_EQ(number_at(data, "progress"), 0.25);
  EXPECT_FALSE(bool_at(data, "terminal"));
  const JsonValue record = stored_record("t-1");
  ASSERT_TRUE(record.is_object());
  EXPECT_EQ(string_at(&record, "command"), "job.status");
  EXPECT_EQ(string_at(&record, "state"), "running");
}

TEST_F(JobSequenceTest, JobStatusMapsTheNotFoundGcpCode) {
  auto channel = std::make_shared<MockChannel>();
  Reply failure;
  failure.error = 14;
  failure.error_message = "task t-1 expired";
  channel->replies["task.get"].push_back(failure);
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("job.status");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "t-1"});
  testing::internal::CaptureStdout();
  testing::internal::CaptureStderr();
  const int code = gda::cli::app::job_sequence(ctx, "status", {"t-1"}, factory(channel));
  const std::string out = testing::internal::GetCapturedStdout();
  testing::internal::GetCapturedStderr();
  EXPECT_EQ(code, 1);
  const JsonValue envelope = parse_envelope(out);
  EXPECT_FALSE(bool_at(&envelope, "ok"));
  const JsonValue* error = member_at(&envelope, "error");
  EXPECT_EQ(string_at(error, "code"), "not_found");
  EXPECT_EQ(string_at(error, "message"), "job t-1 was not found or expired.");
  const JsonValue* data = member_at(&envelope, "data");
  EXPECT_EQ(string_at(data, "state"), "not_found");
  EXPECT_EQ(string_at(data, "task_id"), "t-1");
  EXPECT_EQ(string_at(data, "instance_id"), instance_id_);
  EXPECT_EQ(number_at(data, "generation"), 0.0);
}

TEST_F(JobSequenceTest, JobStatusReportsInterruptedForAForeignBinding) {
  write_jobs_store(store_json("t-1", "other-instance", 0, "running"));
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("job.status");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "t-1"});
  testing::internal::CaptureStdout();
  testing::internal::CaptureStderr();
  const int code = gda::cli::app::job_sequence(ctx, "status", {"t-1"}, factory(channel));
  const std::string out = testing::internal::GetCapturedStdout();
  testing::internal::GetCapturedStderr();
  EXPECT_EQ(code, 1);
  EXPECT_EQ(channel->request_count(), 0u);
  const JsonValue envelope = parse_envelope(out);
  EXPECT_FALSE(bool_at(&envelope, "ok"));
  const JsonValue* error = member_at(&envelope, "error");
  EXPECT_EQ(string_at(error, "code"), "interrupted");
  EXPECT_NE(string_at(error, "message").find("job t-1 belongs to a different instance/generation (other-instance/0)"),
            std::string::npos);
  EXPECT_TRUE(bool_at(error, "interrupted"));
  EXPECT_EQ(string_at(error, "belonged_to_instance_id"), "other-instance");
  const JsonValue* data = member_at(&envelope, "data");
  EXPECT_EQ(string_at(data, "task_id"), "t-1");
  EXPECT_EQ(string_at(data, "instance_id"), instance_id_);
  EXPECT_EQ(number_at(data, "belonged_to_generation"), 0.0);
  const JsonValue record = stored_record("t-1");
  ASSERT_TRUE(record.is_object());
  EXPECT_EQ(string_at(&record, "state"), "interrupted");
  EXPECT_TRUE(bool_at(&record, "terminal"));
}

TEST_F(JobSequenceTest, JobCancelRequiresTheConfirmationEnvelope) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("job.cancel");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "t-1"});
  testing::internal::CaptureStdout();
  testing::internal::CaptureStderr();
  const int code = gda::cli::app::job_sequence(ctx, "cancel", {"t-1"}, factory(channel));
  const std::string out = testing::internal::GetCapturedStdout();
  const std::string err = testing::internal::GetCapturedStderr();
  EXPECT_EQ(code, 4);
  EXPECT_EQ(channel->request_count(), 0u);
  EXPECT_NE(err.find("confirm job.cancel: tool=task.cancel target=instance:" + instance_id_ + " risk=high"),
            std::string::npos);
  const JsonValue envelope = parse_envelope(out);
  EXPECT_FALSE(bool_at(&envelope, "ok"));
  EXPECT_EQ(string_at(&envelope, "command"), "job.cancel");
  const JsonValue* error = member_at(&envelope, "error");
  EXPECT_EQ(string_at(error, "code"), "CONFIRMATION_REQUIRED");
  EXPECT_EQ(string_at(error, "tool"), "task.cancel");
  EXPECT_EQ(string_at(error, "risk"), "high");
  EXPECT_EQ(string_at(error, "target"), "instance:" + instance_id_);
  EXPECT_NE(string_at(error, "args").find("\"key\":\"task_id\""), std::string::npos);
}

TEST_F(JobSequenceTest, JobCancelSendsTaskCancelAndNormalizesTheCancelStage) {
  auto channel = std::make_shared<MockChannel>();
  Reply cancelling;
  cancelling.result = task_json("t-1", instance_id_, 0, "cancelling", "draining", 0.1, "null");
  channel->replies["task.cancel"].push_back(cancelling);
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("job.cancel");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "--confirm", "--reason=custom reason", "t-1"});
  testing::internal::CaptureStdout();
  const int code = gda::cli::app::job_sequence(ctx, "cancel", {"t-1"}, factory(channel));
  const std::string out = testing::internal::GetCapturedStdout();
  EXPECT_EQ(code, 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.method, "task.cancel");
  ASSERT_EQ(request.params.size(), 4u);
  EXPECT_EQ(request.params.at("task_id"), "t-1");
  EXPECT_EQ(request.params.at("generation"), "0");
  EXPECT_EQ(request.params.at("reason"), "custom reason");
  EXPECT_EQ(request.params.at("confirm"), "true");
  const JsonValue envelope = parse_envelope(out);
  EXPECT_TRUE(bool_at(&envelope, "ok"));
  const JsonValue* data = member_at(&envelope, "data");
  EXPECT_EQ(string_at(data, "state"), "cancelling");
  EXPECT_EQ(string_at(data, "cancel_stage"), "draining");
  EXPECT_FALSE(bool_at(data, "cancelled"));
  EXPECT_FALSE(bool_at(data, "terminal"));
}

TEST_F(JobSequenceTest, JobCancelMarksTheCompletedStageWhenTheTaskIsCancelled) {
  auto channel = std::make_shared<MockChannel>();
  Reply cancelled;
  cancelled.result = task_json("t-1", instance_id_, 0, "cancelled", "", 1.0, "null");
  channel->replies["task.cancel"].push_back(cancelled);
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("job.cancel");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "--confirm", "t-1"});
  testing::internal::CaptureStdout();
  const int code = gda::cli::app::job_sequence(ctx, "cancel", {"t-1"}, factory(channel));
  const std::string out = testing::internal::GetCapturedStdout();
  EXPECT_EQ(code, 0);
  const SentRequest request = last_request(channel);
  ASSERT_TRUE(request.found);
  EXPECT_EQ(request.params.at("reason"), "cancelled by gda job cancel");
  EXPECT_EQ(request.params.at("confirm"), "true");
  const JsonValue envelope = parse_envelope(out);
  const JsonValue* data = member_at(&envelope, "data");
  EXPECT_EQ(string_at(data, "cancel_stage"), "completed");
  EXPECT_TRUE(bool_at(data, "cancelled"));
  EXPECT_TRUE(bool_at(data, "terminal"));
}

TEST_F(JobSequenceTest, JobLogsSubscribesThenResumesFromTheCursor) {
  write_jobs_store(store_json("t-1", instance_id_, 0, "running"));
  auto channel = std::make_shared<MockChannel>();
  Reply subscribe;
  subscribe.result = R"({"subscription_id":"sub-1"})";
  channel->replies["events.subscribe"].push_back(subscribe);
  Reply resume;
  resume.result =
      std::string(R"({"delivered":2,"events":[)") +
      R"({"seq":4,"instance_id":")" + instance_id_ + R"(","task_id":"t-1","event_type":"job.progress","traceparent":"","request_id":"r1","payload":{"p":4}},)" +
      R"({"seq":5,"instance_id":")" + instance_id_ + R"(","task_id":"t-1","event_type":"job.done","traceparent":"","request_id":"r2","payload":null},)" +
      R"({"seq":6,"instance_id":")" + instance_id_ + R"(","task_id":"other","event_type":"job.progress","traceparent":"","request_id":"r3","payload":{}}]})";
  channel->replies["events.resume"].push_back(resume);
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("job.logs");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "--task-id=t-1", "--cursor=4", "--limit=20"});
  testing::internal::CaptureStdout();
  const int code = gda::cli::app::job_sequence(ctx, "logs", {}, factory(channel));
  const std::string out = testing::internal::GetCapturedStdout();
  EXPECT_EQ(code, 0);
  const std::vector<SentRequest> requests = sent_requests(channel);
  ASSERT_EQ(requests.size(), 2u);
  EXPECT_EQ(requests[0].method, "events.subscribe");
  ASSERT_EQ(requests[0].params.size(), 2u);
  EXPECT_EQ(requests[0].params.at("cursor"), "4");
  EXPECT_EQ(requests[0].params.at("event_type"), "all");
  EXPECT_EQ(requests[1].method, "events.resume");
  ASSERT_EQ(requests[1].params.size(), 2u);
  EXPECT_EQ(requests[1].params.at("subscription_id"), "sub-1");
  EXPECT_EQ(requests[1].params.at("limit"), "20");
  const JsonValue envelope = parse_envelope(out);
  EXPECT_TRUE(bool_at(&envelope, "ok"));
  const JsonValue* data = member_at(&envelope, "data");
  EXPECT_EQ(string_at(data, "task_id"), "t-1");
  EXPECT_EQ(string_at(data, "instance_id"), instance_id_);
  EXPECT_EQ(number_at(data, "cursor"), 4.0);
  EXPECT_EQ(number_at(data, "next_cursor"), 7.0);
  EXPECT_EQ(number_at(data, "delivered"), 2.0);
  EXPECT_EQ(number_at(data, "count"), 2.0);
  EXPECT_FALSE(bool_at(data, "detached"));
  const JsonValue* events = array_at(data, "events");
  ASSERT_NE(events, nullptr);
  ASSERT_EQ(events->size(), 2u);
  EXPECT_EQ(number_at(&events->items()[0], "seq"), 4.0);
  EXPECT_EQ(string_at(&events->items()[0], "event_type"), "job.progress");
  EXPECT_EQ(string_at(&events->items()[0], "task_id"), "t-1");
  EXPECT_EQ(number_at(member_at(&events->items()[0], "payload"), "p"), 4.0);
  EXPECT_EQ(number_at(&events->items()[1], "seq"), 5.0);
  const JsonValue record = stored_record("t-1");
  ASSERT_TRUE(record.is_object());
  EXPECT_EQ(number_at(&record, "cursor"), 7.0);
}

TEST_F(JobSequenceTest, JobLogsMapsTheExpiredCursorToResyncRequired) {
  auto channel = std::make_shared<MockChannel>();
  Reply expired;
  expired.error = 10;
  expired.error_message = "cursor expired";
  channel->replies["events.subscribe"].push_back(expired);
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("job.logs");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str()});
  testing::internal::CaptureStdout();
  testing::internal::CaptureStderr();
  const int code = gda::cli::app::job_sequence(ctx, "logs", {}, factory(channel));
  const std::string out = testing::internal::GetCapturedStdout();
  testing::internal::GetCapturedStderr();
  EXPECT_EQ(code, 1);
  const std::vector<SentRequest> requests = sent_requests(channel);
  ASSERT_EQ(requests.size(), 1u);
  EXPECT_EQ(requests[0].method, "events.subscribe");
  EXPECT_EQ(requests[0].params.at("cursor"), "0");
  EXPECT_EQ(requests[0].params.at("event_type"), "all");
  const JsonValue envelope = parse_envelope(out);
  EXPECT_FALSE(bool_at(&envelope, "ok"));
  const JsonValue* error = member_at(&envelope, "error");
  EXPECT_EQ(string_at(error, "code"), "resync_required");
  EXPECT_EQ(string_at(error, "message"), "event cursor 0 expired; re-subscribe from 0.");
  const JsonValue* data = member_at(&envelope, "data");
  EXPECT_EQ(number_at(data, "cursor"), 0.0);
  EXPECT_EQ(string_at(data, "instance_id"), instance_id_);
}

TEST_F(JobSequenceTest, JobWaitPollsUntilTheTerminalState) {
  auto channel = std::make_shared<MockChannel>();
  Reply running;
  running.result = task_json("t-1", instance_id_, 0, "running", "", 0.2, "null");
  Reply done;
  done.result = task_json("t-1", instance_id_, 0, "succeeded", "", 1.0, R"({"value":42})");
  channel->replies["task.get"].push_back(running);
  channel->replies["task.get"].push_back(done);
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command("job.wait");
  ASSERT_NE(command, nullptr);
  CommandContext ctx = command_context(*command, {id_flag.c_str(), "--progress", "t-1"});
  testing::internal::CaptureStdout();
  testing::internal::CaptureStderr();
  const int code = gda::cli::app::job_sequence(ctx, "wait", {"t-1"}, factory(channel));
  const std::string out = testing::internal::GetCapturedStdout();
  const std::string err = testing::internal::GetCapturedStderr();
  EXPECT_EQ(code, 0);
  const std::vector<SentRequest> requests = sent_requests(channel);
  ASSERT_EQ(requests.size(), 2u);
  EXPECT_EQ(requests[0].method, "task.get");
  EXPECT_EQ(requests[0].params.at("task_id"), "t-1");
  EXPECT_EQ(requests[0].params.at("generation"), "0");
  EXPECT_EQ(requests[1].method, "task.get");
  EXPECT_NE(err.find(R"({"kind":"progress","command":"job.wait","state":"running","task_id":"t-1"})"),
            std::string::npos);
  EXPECT_NE(err.find(R"({"kind":"progress","command":"job.wait","state":"succeeded","task_id":"t-1"})"),
            std::string::npos);
  const JsonValue envelope = parse_envelope(out);
  EXPECT_TRUE(bool_at(&envelope, "ok"));
  const JsonValue* data = member_at(&envelope, "data");
  EXPECT_EQ(string_at(data, "state"), "succeeded");
  EXPECT_TRUE(bool_at(data, "terminal"));
  EXPECT_FALSE(bool_at(data, "detached"));
  EXPECT_EQ(number_at(data, "reconnects"), 0.0);
  const JsonValue* result = member_at(data, "result");
  ASSERT_NE(result, nullptr);
  EXPECT_EQ(result->size(), 1u);
  const JsonValue record = stored_record("t-1");
  ASSERT_TRUE(record.is_object());
  EXPECT_EQ(string_at(&record, "state"), "succeeded");
  EXPECT_TRUE(bool_at(&record, "terminal"));
}

TEST_F(JobSequenceTest, JobGetAndCleanKeepTheUsageContract) {
  auto channel = std::make_shared<MockChannel>();
  const std::string id_flag = "--id=" + instance_id_;
  const gda::cli::spec::CommandSpec* get_command = gda::cli::spec::find_command("job.get");
  ASSERT_NE(get_command, nullptr);
  CommandContext get_ctx = command_context(*get_command, {id_flag.c_str(), "t-1"});
  testing::internal::CaptureStdout();
  testing::internal::CaptureStderr();
  const int get_code = gda::cli::app::job_sequence(get_ctx, "get", {"t-1"}, factory(channel));
  const std::string get_out = testing::internal::GetCapturedStdout();
  testing::internal::GetCapturedStderr();
  EXPECT_EQ(get_code, 3);
  const JsonValue get_envelope = parse_envelope(get_out);
  EXPECT_FALSE(bool_at(&get_envelope, "ok"));
  const JsonValue* get_error = member_at(&get_envelope, "error");
  EXPECT_EQ(string_at(get_error, "code"), "USAGE_ERROR");
  EXPECT_EQ(string_at(get_error, "message"), "job requires list, status, wait, cancel, or logs");
  const gda::cli::spec::CommandSpec* clean_command = gda::cli::spec::find_command("job.clean");
  ASSERT_NE(clean_command, nullptr);
  CommandContext clean_ctx = command_context(*clean_command, {id_flag.c_str()});
  testing::internal::CaptureStdout();
  testing::internal::CaptureStderr();
  const int clean_code = gda::cli::app::job_sequence(clean_ctx, "clean", {}, factory(channel));
  const std::string clean_out = testing::internal::GetCapturedStdout();
  testing::internal::GetCapturedStderr();
  EXPECT_EQ(clean_code, 3);
  const JsonValue clean_envelope = parse_envelope(clean_out);
  EXPECT_EQ(string_at(member_at(&clean_envelope, "error"), "message"),
            "job requires list, status, wait, cancel, or logs");
  EXPECT_EQ(channel->request_count(), 0u);
}
