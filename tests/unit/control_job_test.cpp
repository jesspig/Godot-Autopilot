#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "core/control/job_service.hpp"
#include "tools/base/job_wait.hpp"
#include "core/protocol/gcp_envelope.hpp"

namespace {

using namespace gda::control;
namespace gcp = gda::gcp;

TEST(ControlJobTest, CreateGetAndGenerationIsolation) {
  JobService service(1000);
  const TaskRecord record = service.create("inst-1", 1, "task-1", 100, 1000);
  EXPECT_EQ(record.state, gcp::TaskState::pending);
  EXPECT_EQ(record.ttl_ms, 100);
  EXPECT_EQ(record.created_at_ms, 1000);

  const TaskKey key{"inst-1", 1, "task-1"};
  ASSERT_TRUE(service.exists(key));
  const std::optional<TaskRecord> fetched = service.get(key);
  ASSERT_TRUE(fetched.has_value());
  EXPECT_EQ(fetched->key.task_id, "task-1");

  const TaskKey stale{"inst-1", 0, "task-1"};
  EXPECT_FALSE(service.exists(stale));
  EXPECT_FALSE(service.get(stale).has_value());
  const TaskKey wrong_instance{"inst-2", 1, "task-1"};
  EXPECT_FALSE(service.exists(wrong_instance));

  service.set_generation("inst-1", 2);
  EXPECT_EQ(service.generation("inst-1"), 2);
  EXPECT_EQ(service.generation("other"), 0);
  EXPECT_EQ(service.list("inst-1", 1).size(), 1u);
  EXPECT_TRUE(service.list("inst-1", 2).empty());
}

TEST(ControlJobTest, ProgressResultAndTerminalGuard) {
  JobService service;
  const std::string id = service.make_task_id();
  const TaskKey key{"inst-1", 1, id};
  service.create("inst-1", 1, id, 0, 0);
  EXPECT_TRUE(service.set_progress(key, 250, "working", 10));
  const std::optional<TaskRecord> progressed = service.get(key);
  ASSERT_TRUE(progressed.has_value());
  EXPECT_EQ(progressed->progress, 100);
  EXPECT_EQ(progressed->progress_message, "working");
  EXPECT_TRUE(service.advance(key, gcp::TaskState::running, 20));
  EXPECT_TRUE(service.set_result(key, "done", 30));
  const std::optional<TaskRecord> finished = service.get(key);
  ASSERT_TRUE(finished.has_value());
  EXPECT_EQ(finished->state, gcp::TaskState::succeeded);
  EXPECT_EQ(finished->result, "done");
  EXPECT_FALSE(service.set_progress(key, 5, "late", 40));
  EXPECT_FALSE(service.advance(key, gcp::TaskState::running, 40));
  EXPECT_FALSE(service.fail(key, gcp::ErrorCode::result_unknown, "late", 40));

  const std::string failed_id = service.make_task_id();
  const TaskKey failed_key{"inst-1", 1, failed_id};
  service.create("inst-1", 1, failed_id, 0, 0);
  EXPECT_TRUE(service.fail(failed_key, gcp::ErrorCode::result_unknown, "boom", 5));
  const std::optional<TaskRecord> failed = service.get(failed_key);
  ASSERT_TRUE(failed.has_value());
  EXPECT_EQ(failed->state, gcp::TaskState::failed);
  EXPECT_EQ(failed->error, gcp::ErrorCode::result_unknown);
}

TEST(ControlJobTest, CancellationStagesAdvanceMonotonically) {
  JobService service;
  const std::string id = service.make_task_id();
  const TaskKey key{"inst-1", 1, id};
  service.create("inst-1", 1, id, 0, 0);
  EXPECT_TRUE(service.advance(key, gcp::TaskState::running, 10));
  EXPECT_TRUE(service.request_cancel(key, 11));
  EXPECT_EQ(service.get(key)->state, gcp::TaskState::cancelling);
  EXPECT_EQ(service.get(key)->cancel_stage, gcp::CancelStage::requested);
  EXPECT_FALSE(service.advance_cancel(key, gcp::CancelStage::draining, 12));
  EXPECT_TRUE(
      service.advance_cancel(key, gcp::CancelStage::acknowledged, 12));
  EXPECT_TRUE(service.advance_cancel(key, gcp::CancelStage::draining, 13));
  EXPECT_TRUE(service.advance_cancel(key, gcp::CancelStage::completed, 14));
  EXPECT_EQ(service.get(key)->state, gcp::TaskState::cancelled);
  EXPECT_FALSE(service.request_cancel(key, 15));
}

TEST(ControlJobTest, TtlExpiryAndSnapshotRestore) {
  JobService source;
  const std::string id = source.make_task_id();
  const TaskKey key{"inst-1", 1, id};
  source.create("inst-1", 1, id, 100, 1000);
  EXPECT_TRUE(source.advance(key, gcp::TaskState::running, 1010));
  EXPECT_TRUE(source.set_progress(key, 40, "half", 1015));
  const std::string text = source.snapshot();
  EXPECT_FALSE(text.empty());

  JobService restored;
  ASSERT_TRUE(restored.restore(text));
  const std::optional<TaskRecord> recovered = restored.get(key);
  ASSERT_TRUE(recovered.has_value());
  EXPECT_EQ(recovered->state, gcp::TaskState::running);
  EXPECT_EQ(recovered->progress, 40);
  EXPECT_EQ(recovered->progress_message, "half");
  EXPECT_TRUE(restored.fail(key, gcp::ErrorCode::result_unknown, "boom", 1020));
  EXPECT_EQ(restored.expire(1119), 0u);
  EXPECT_EQ(restored.expire(1120), 1u);
  EXPECT_EQ(restored.size(), 0u);
  EXPECT_FALSE(restored.restore("broken\nline"));
}

TEST(ControlJobTest, RestoreCorruptSnapshotKeepsPreviousTasks) {
  JobService service;
  const std::string id = service.make_task_id();
  const TaskKey key{"inst-1", 1, id};
  service.create("inst-1", 1, id, 0, 0);

  EXPECT_FALSE(service.restore("junk"));
  EXPECT_EQ(service.size(), 1u);
  ASSERT_TRUE(service.get(key).has_value());
  EXPECT_FALSE(service.restore("inst\tx\ttask-1\t0\t0\tm\tr\t0\te\t0\t0\t0\t0"));
  EXPECT_EQ(service.size(), 1u);
  ASSERT_TRUE(service.get(key).has_value());
}

TEST(ControlJobTest, WaitJobBindsRequestAndCollectsResult) {
  godot_autopilot::job_wait::clear();
  const std::string id = godot_autopilot::job_wait::start(
      "pending", 77, 100, "{\"kind\":\"pending\"}");
  ASSERT_FALSE(id.empty());
  const std::optional<TaskRecord> record = godot_autopilot::job_wait::get(id);
  ASSERT_TRUE(record.has_value());
  EXPECT_EQ(record->kind, "pending");
  EXPECT_EQ(record->request_id, 77);
  EXPECT_TRUE(godot_autopilot::job_wait::bind(id, 88));
  ASSERT_TRUE(godot_autopilot::job_wait::by_request(88).has_value());
  EXPECT_EQ(godot_autopilot::job_wait::by_request(88)->key.task_id, id);
  EXPECT_TRUE(godot_autopilot::job_wait::finish(
      id, godot_autopilot::util::JsonValue::Parse(R"({"ok":true})")));
  EXPECT_EQ(godot_autopilot::job_wait::get(id)->state,
            gcp::TaskState::succeeded);
  EXPECT_TRUE(godot_autopilot::job_wait::release(id));
  EXPECT_FALSE(godot_autopilot::job_wait::get(id).has_value());
}

TEST(ControlJobTest, WaitJobTimeoutAndCancel) {
  godot_autopilot::job_wait::clear();
  const std::string timed = godot_autopilot::job_wait::start("game", 11, 5, "eval");
  ASSERT_FALSE(timed.empty());
  godot_autopilot::job_wait::service().expire(
      godot_autopilot::job_wait::now_ms() + 20);
  EXPECT_FALSE(godot_autopilot::job_wait::get(timed).has_value());

  const std::string cancelled =
      godot_autopilot::job_wait::start("os_process", 12, 1000, "{}");
  ASSERT_FALSE(cancelled.empty());
  EXPECT_TRUE(godot_autopilot::job_wait::cancel(cancelled));
  EXPECT_EQ(godot_autopilot::job_wait::get(cancelled)->state,
            gcp::TaskState::cancelling);
  const TaskKey cancel_key{godot_autopilot::job_wait::kOwner, 0, cancelled};
  EXPECT_TRUE(godot_autopilot::job_wait::service().advance_cancel(
      cancel_key, gcp::CancelStage::acknowledged, 10));
  EXPECT_TRUE(godot_autopilot::job_wait::service().advance_cancel(
      cancel_key, gcp::CancelStage::draining, 11));
  EXPECT_TRUE(godot_autopilot::job_wait::service().advance_cancel(
      cancel_key, gcp::CancelStage::completed, 12));
  EXPECT_EQ(godot_autopilot::job_wait::get(cancelled)->state,
            gcp::TaskState::cancelled);
  godot_autopilot::job_wait::clear();
}

TEST(ControlJobTest, WaitJobOwnerAndConcurrencyLimit) {
  godot_autopilot::job_wait::clear();
  JobService service;
  const TaskRecord record =
      service.create("inst-1", 3, "owned", 0, 0, "game", 42, "eval");
  EXPECT_EQ(record.kind, "game");
  EXPECT_EQ(record.request_id, 42);
  EXPECT_TRUE(service.bind_request(TaskKey{"inst-1", 3, "owned"}, 43));
  ASSERT_TRUE(service.find_by_request(43).has_value());
  EXPECT_TRUE(service.cancel_by_request(43, 10));
  EXPECT_FALSE(service.get(TaskKey{"inst-2", 3, "owned"}).has_value());
  EXPECT_FALSE(service.get(TaskKey{"inst-1", 2, "owned"}).has_value());

  std::vector<std::string> ids;
  for (std::size_t i = 0; i < godot_autopilot::job_wait::kMaxConcurrent; ++i) {
    const std::string id =
        godot_autopilot::job_wait::start("game", static_cast<int64_t>(i) + 1,
                                         30000, "eval");
    ASSERT_FALSE(id.empty());
    ids.push_back(id);
  }
  EXPECT_TRUE(godot_autopilot::job_wait::start("game", 999, 30000, "eval").empty());
  for (const std::string &id : ids) {
    EXPECT_TRUE(godot_autopilot::job_wait::release(id));
  }
}

} // namespace
