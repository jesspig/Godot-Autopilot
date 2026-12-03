#include "core/command_queue.hpp"
#include "tools/base/dispatch.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <thread>

using godot_autopilot::CommandQueue;
using godot_autopilot::dispatch::SubmitOutcome;
using godot_autopilot::util::JsonValue;

namespace {

JsonValue value_result(int64_t value) {
  JsonValue result(JsonValue::object_tag);
  result["value"] = JsonValue(value);
  return result;
}

} // namespace

namespace {

class QueueDrainer {
 public:
  explicit QueueDrainer(CommandQueue &queue) : queue_(queue) {
    worker_ = std::thread([this] {
      while (!stop_.load(std::memory_order_acquire)) {
        queue_.drain();
        std::this_thread::sleep_for(kPollInterval);
      }
    });
  }

  ~QueueDrainer() {
    stop_.store(true, std::memory_order_release);
    worker_.join();
  }

  QueueDrainer(const QueueDrainer &) = delete;
  QueueDrainer &operator=(const QueueDrainer &) = delete;

 private:
  static constexpr std::chrono::milliseconds kPollInterval{1};
  CommandQueue &queue_;
  std::atomic<bool> stop_{false};
  std::thread worker_;
};

} // namespace

TEST(CommandQueueTest, SubmitDrainReturnsValuesInOrder) {
    CommandQueue q;
    auto f1 = q.submit([] { return 1; });
    auto f2 = q.submit([] { return 2; });
    auto f3 = q.submit([] { return 3; });
    q.drain();
    EXPECT_EQ(f1.get(), 1);
    EXPECT_EQ(f2.get(), 2);
    EXPECT_EQ(f3.get(), 3);
}

TEST(CommandQueueTest, VoidTaskRunsAndCompletes) {
    CommandQueue q;
    bool ran = false;
    auto f = q.submit([&ran] { ran = true; });
    q.drain();
    f.get();
    EXPECT_TRUE(ran);
}

TEST(CommandQueueTest, ExceptionPropagatesThroughFuture) {
    CommandQueue q;
    auto f = q.submit([]() -> int { throw std::runtime_error("boom"); });
    q.drain();
    EXPECT_THROW(f.get(), std::runtime_error);
}

TEST(CommandQueueTest, CrossThreadSubmitDrainedOnMainThread) {
    CommandQueue q;
    std::future<int> f1;
    std::future<int> f2;
    std::thread worker([&] {
        f1 = q.submit([] { return 10; });
        f2 = q.submit([] { return 20; });
    });
    worker.join();
    q.drain();
    EXPECT_EQ(f1.get(), 10);
    EXPECT_EQ(f2.get(), 20);
}

TEST(CommandQueueTest, TasksExecuteOnDrainingThread) {
    CommandQueue q;
    std::thread::id executed;
    auto f = q.submit([&executed] { executed = std::this_thread::get_id(); });
    std::thread drainer([&] { q.drain(); });
    const auto drainer_id = drainer.get_id();
    drainer.join();
    f.get();
    EXPECT_EQ(executed, drainer_id);
    EXPECT_NE(executed, std::this_thread::get_id());
}

TEST(CommandQueueTest, IsMainThreadFlipsAfterDrain) {
    CommandQueue q;
    EXPECT_FALSE(q.is_main_thread());
    q.drain();
    EXPECT_TRUE(q.is_main_thread());
    std::thread other([&] { EXPECT_FALSE(q.is_main_thread()); });
    other.join();
}

TEST(CommandQueueTest, EmptyDrainIsHarmless) {
    CommandQueue q;
    q.drain();
    q.drain();
    EXPECT_TRUE(q.is_main_thread());
}

TEST(CommandQueueTest, CancelRemovesQueuedTaskAndRejectsFuture) {
    CommandQueue q;
    bool ran = false;
    auto tracked = q.submit_tracked([&ran] { ran = true; });
    EXPECT_TRUE(q.cancel(tracked.id));
    q.drain();
    EXPECT_FALSE(ran);
    EXPECT_THROW(tracked.future.get(), std::runtime_error);
    EXPECT_EQ(q.stats().cancelled, 1u);
}

TEST(CommandQueueTest, CancelExecutedTaskReturnsFalse) {
    CommandQueue q;
    bool ran = false;
    auto tracked = q.submit_tracked([&ran] { ran = true; });
    q.drain();
    EXPECT_TRUE(ran);
    EXPECT_FALSE(q.cancel(tracked.id));
    tracked.future.get();
}

TEST(CommandQueueTest, CancelUnknownIdReturnsFalse) {
    CommandQueue q;
    EXPECT_FALSE(q.cancel(12345));
    EXPECT_FALSE(q.cancel(0));
}

TEST(CommandQueueTest, LastDrainAgeAdvancesAfterDrain) {
    CommandQueue q;
    EXPECT_EQ(q.last_drain_age_ms(), -1);
    q.drain();
    EXPECT_GE(q.last_drain_age_ms(), 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    EXPECT_GE(q.last_drain_age_ms(), 1);
}

TEST(CommandQueueTest, ProductionBudgetSubmitCompletesWithinBudget) {
    constexpr int64_t kBudgetMs = 1000;
    CommandQueue q;
    QueueDrainer drainer(q);
    std::thread::id executed_on;
    const SubmitOutcome outcome = godot_autopilot::dispatch::submit_with_budget(
        q, godot_autopilot::dispatch::make_submit_request("budget_ok", kBudgetMs),
        [&executed_on] {
          executed_on = std::this_thread::get_id();
          return value_result(42);
        });
    EXPECT_TRUE(outcome.ok);
    EXPECT_FALSE(outcome.timed_out);
    EXPECT_FALSE(outcome.cancelled);
    EXPECT_GE(outcome.waited_ms, 0);
    EXPECT_LE(outcome.waited_ms, kBudgetMs);
    ASSERT_NE(outcome.result.Find("value"), nullptr);
    EXPECT_EQ(outcome.result["value"].GetInt(), 42);
    EXPECT_NE(executed_on, std::thread::id());
    EXPECT_NE(executed_on, std::this_thread::get_id());
}

TEST(CommandQueueTest, ProductionBudgetSubmitRunsInlineOnOwnerThread) {
    constexpr int64_t kBudgetMs = 1000;
    CommandQueue q;
    q.drain();
    ASSERT_TRUE(q.is_main_thread());
    bool ran = false;
    const CommandQueue::Stats before = q.stats();
    const SubmitOutcome outcome = godot_autopilot::dispatch::submit_with_budget(
        q, godot_autopilot::dispatch::make_submit_request("budget_inline", kBudgetMs),
        [&ran] {
          ran = true;
          return value_result(7);
        });
    EXPECT_TRUE(outcome.ok);
    EXPECT_FALSE(outcome.timed_out);
    EXPECT_FALSE(outcome.cancelled);
    EXPECT_TRUE(ran);
    EXPECT_GE(outcome.waited_ms, 0);
    EXPECT_EQ(q.stats().pending, 0u);
    EXPECT_EQ(q.stats().submitted, before.submitted);
    EXPECT_EQ(q.stats().executed, before.executed);
}

TEST(CommandQueueTest, ProductionBudgetSubmitChecksInlineBudgetOnOwnerThread) {
    CommandQueue q;
    q.drain();
    ASSERT_TRUE(q.is_main_thread());
    const SubmitOutcome outcome = godot_autopilot::dispatch::submit_with_budget(
        q, godot_autopilot::dispatch::make_submit_request("budget_inline_slow", 1),
        [] {
          std::this_thread::sleep_for(std::chrono::milliseconds(5));
          return value_result(9);
        });
    EXPECT_FALSE(outcome.ok);
    EXPECT_TRUE(outcome.timed_out);
    EXPECT_FALSE(outcome.cancelled);
    EXPECT_GE(outcome.waited_ms, 1);
    const JsonValue *code = outcome.result.Find("code");
    ASSERT_NE(code, nullptr);
    EXPECT_EQ(code->GetString(), "main_thread_timeout");
}

TEST(CommandQueueTest, ProductionBudgetSubmitNonPositiveBudgetTimesOutOffThread) {
    CommandQueue q;
    const uint64_t cancelled_before = q.stats().cancelled;
    bool ran = false;
    const SubmitOutcome outcome = godot_autopilot::dispatch::submit_with_budget(
        q, godot_autopilot::dispatch::make_submit_request("budget_zero", 0),
        [&ran] {
          ran = true;
          return value_result(5);
        });
    EXPECT_FALSE(outcome.ok);
    EXPECT_TRUE(outcome.timed_out);
    EXPECT_TRUE(outcome.cancelled);
    EXPECT_GE(outcome.waited_ms, 0);
    EXPECT_EQ(q.stats().cancelled, cancelled_before + 1);
    q.drain();
    EXPECT_FALSE(ran);
}

TEST(CommandQueueTest, ProductionBudgetSubmitNegativeBudgetTimesOutOffThread) {
    CommandQueue q;
    const SubmitOutcome outcome = godot_autopilot::dispatch::submit_with_budget(
        q, godot_autopilot::dispatch::make_submit_request("budget_negative", -5),
        [] { return value_result(5); });
    EXPECT_FALSE(outcome.ok);
    EXPECT_TRUE(outcome.timed_out);
    EXPECT_TRUE(outcome.cancelled);
}

TEST(CommandQueueTest, ProductionBudgetSubmitTimeoutCancelsPendingTask) {
    CommandQueue q;
    bool ran = false;
    const SubmitOutcome outcome = godot_autopilot::dispatch::submit_with_budget(
        q, godot_autopilot::dispatch::make_submit_request("budget_timeout", 50),
        [&ran] {
          ran = true;
          return value_result(1);
        });
    EXPECT_FALSE(outcome.ok);
    EXPECT_TRUE(outcome.timed_out);
    EXPECT_TRUE(outcome.cancelled);
    EXPECT_GE(outcome.waited_ms, 0);
    q.drain();
    EXPECT_FALSE(ran);
}

TEST(CommandQueueTest, ProductionBudgetSubmitTimeoutIncrementsCancelledCounter) {
    CommandQueue q;
    const uint64_t cancelled_before = q.stats().cancelled;
    const SubmitOutcome outcome = godot_autopilot::dispatch::submit_with_budget(
        q, godot_autopilot::dispatch::make_submit_request("budget_cancel", 30),
        [] { return value_result(7); });
    EXPECT_TRUE(outcome.timed_out);
    EXPECT_EQ(q.stats().cancelled, cancelled_before + 1);
}

TEST(CommandQueueTest, CloseClearsMainThreadBinding) {
    CommandQueue q;
    q.drain();
    ASSERT_TRUE(q.is_main_thread());
    q.close();
    EXPECT_TRUE(q.is_closed());
    EXPECT_FALSE(q.is_main_thread());
    EXPECT_FALSE(q.drain());
    EXPECT_FALSE(q.is_main_thread());
}

TEST(CommandQueueTest, ClosedQueueRejectsSubmitOnFormerMainThread) {
    CommandQueue q;
    q.drain();
    q.close();
    bool ran = false;
    auto future = q.submit([&ran] { ran = true; });
    EXPECT_FALSE(ran);
    EXPECT_THROW(future.get(), CommandQueue::Rejected);
    EXPECT_EQ(q.stats().rejected_closed, 1u);
}

TEST(CommandQueueTest, ProductionBudgetSubmitRejectsClosedQueueBeforeSubmitting) {
    CommandQueue q;
    q.drain();
    q.close();
    bool ran = false;
    const SubmitOutcome outcome = godot_autopilot::dispatch::submit_with_budget(
        q, godot_autopilot::dispatch::make_submit_request("budget_closed", 1000),
        [&ran] {
          ran = true;
          return value_result(1);
        });
    EXPECT_FALSE(outcome.ok);
    EXPECT_FALSE(outcome.timed_out);
    EXPECT_FALSE(outcome.cancelled);
    EXPECT_FALSE(ran);
    ASSERT_NE(outcome.result.Find("error"), nullptr);
    EXPECT_NE(outcome.result.Find("error")->GetString().find("closed"),
              std::string::npos);
    EXPECT_EQ(q.stats().rejected_closed, 0u);
}

TEST(CommandQueueTest, ProductionBudgetSubmitRunsInlineOnOwnerThreadWithZeroBudget) {
    CommandQueue q;
    q.drain();
    bool ran = false;
    const uint64_t cancelled_before = q.stats().cancelled;
    const SubmitOutcome outcome = godot_autopilot::dispatch::submit_with_budget(
        q, godot_autopilot::dispatch::make_submit_request("budget_owner_zero", 0),
        [&ran] {
          ran = true;
          return value_result(3);
        });
    EXPECT_TRUE(outcome.ok);
    EXPECT_FALSE(outcome.timed_out);
    EXPECT_FALSE(outcome.cancelled);
    EXPECT_TRUE(ran);
    EXPECT_EQ(q.stats().cancelled, cancelled_before);
}

TEST(CommandQueueTest, ProductionBudgetSubmitRunsInlineOnOwnerThreadWithNegativeBudget) {
    CommandQueue q;
    q.drain();
    bool ran = false;
    const SubmitOutcome outcome = godot_autopilot::dispatch::submit_with_budget(
        q, godot_autopilot::dispatch::make_submit_request("budget_owner_negative", -1),
        [&ran] {
          ran = true;
          return value_result(4);
        });
    EXPECT_TRUE(outcome.ok);
    EXPECT_FALSE(outcome.timed_out);
    EXPECT_FALSE(outcome.cancelled);
    EXPECT_TRUE(ran);
}

TEST(CommandQueueTest, FullQueueDoesNotBlockOwnerThreadBudgetSubmit) {
    CommandQueue q(1);
    q.drain();
    auto pending = q.submit([] { return 11; });
    bool ran = false;
    const uint64_t rejected_before = q.stats().rejected_full;
    const SubmitOutcome outcome = godot_autopilot::dispatch::submit_with_budget(
        q, godot_autopilot::dispatch::make_submit_request("budget_full_owner", 1000),
        [&ran] {
          ran = true;
          return value_result(11);
        });
    EXPECT_TRUE(outcome.ok);
    EXPECT_FALSE(outcome.timed_out);
    EXPECT_FALSE(outcome.cancelled);
    EXPECT_TRUE(ran);
    EXPECT_EQ(q.stats().rejected_full, rejected_before);
    EXPECT_EQ(q.stats().pending, 1u);
    q.drain();
    EXPECT_EQ(pending.get(), 11);
}

TEST(CommandQueueTest, CloseRejectsPendingTasksAndClearsBinding) {
    CommandQueue q;
    auto pending = q.submit([] { return 13; });
    q.close();
    EXPECT_FALSE(q.is_main_thread());
    EXPECT_EQ(q.stats().pending, 0u);
    EXPECT_EQ(q.stats().dropped_on_close, 1u);
    EXPECT_THROW(pending.get(), CommandQueue::Rejected);
}
