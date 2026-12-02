#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/control/event_service.hpp"
#include "core/control/request_ledger.hpp"
#include "core/protocol/gcp_envelope.hpp"
#include "support/control_fixture.hpp"

namespace {

using namespace gda::control;
using namespace gda::control::fixture;
namespace gcp = gda::gcp;

TEST(ControlEventTest, PublishSeqIsMonotonicAndCursorValidation) {
  EventService service;
  const EventRecord first =
      service.publish("inst-1", "task.updated", "a", fixture::traceparent(1));
  const EventRecord second = service.publish(
      "inst-1", "task.updated", "b", fixture::traceparent(2), "task-1");
  EXPECT_EQ(first.seq, 1u);
  EXPECT_EQ(second.seq, 2u);
  EXPECT_EQ(service.next_seq(), 3u);
  EXPECT_EQ(service.highest_seq("inst-1"), 2u);
  EXPECT_EQ(service.highest_seq("nope"), 0u);
  EXPECT_TRUE(service.cursor_valid("inst-1", 0));
  EXPECT_TRUE(service.cursor_valid("inst-1", 2));
  EXPECT_FALSE(service.cursor_valid("inst-1", 3));
  EXPECT_FALSE(service.cursor_valid("", 0));
  EXPECT_EQ(service.size(), 2u);
}

TEST(ControlEventTest, SubscribePollAdvancesCursor) {
  EventService service(100, 1000);
  service.publish("inst-1", "task.updated", "1");
  service.publish("inst-1", "task.updated", "2");
  service.publish("inst-1", "log", "3");
  const std::string id = service.subscribe("inst-1", "task.updated", 0);
  ASSERT_FALSE(id.empty());
  EXPECT_EQ(service.pending_for(id), 2u);
  gcp::Backpressure pressure = gcp::Backpressure::none;
  const std::vector<EventRecord> batch = service.poll(id, 10, &pressure);
  ASSERT_EQ(batch.size(), 2u);
  EXPECT_EQ(batch[0].seq, 1u);
  EXPECT_EQ(batch[1].seq, 2u);
  EXPECT_EQ(pressure, gcp::Backpressure::none);
  EXPECT_EQ(service.pending_for(id), 0u);
  EXPECT_TRUE(service.poll(id, 10).empty());
  EXPECT_TRUE(service.unsubscribe(id));
  EXPECT_FALSE(service.unsubscribe(id));
}

TEST(ControlEventTest, BackpressureHardTruncatesPollAndAdvancesCursor) {
  EventService service(1, 2);
  service.publish("inst-1", "task.updated", "1");
  service.publish("inst-1", "task.updated", "2");
  const std::string id = service.subscribe("inst-1", "", 0);
  ASSERT_FALSE(id.empty());
  EXPECT_EQ(service.backpressure(id), gcp::Backpressure::hard);
  gcp::Backpressure pressure = gcp::Backpressure::none;
  const std::vector<EventRecord> first = service.poll(id, 1, &pressure);
  ASSERT_EQ(first.size(), 1u);
  EXPECT_EQ(first[0].seq, 1u);
  EXPECT_EQ(pressure, gcp::Backpressure::hard);
  EXPECT_EQ(service.pending_for(id), 1u);
  const std::vector<EventRecord> second = service.poll(id, 10, &pressure);
  ASSERT_EQ(second.size(), 1u);
  EXPECT_EQ(second[0].seq, 2u);
  EXPECT_EQ(service.pending_for(id), 0u);
}

TEST(ControlEventTest, RingBufferEvictionRaisesFloorAndExpiresCursor) {
  EventService service;
  for (std::size_t index = 0; index < EventService::kRingCapacity; ++index) {
    service.publish("inst-1", "a", std::to_string(index));
  }
  EXPECT_EQ(service.size(), EventService::kRingCapacity);
  const std::uint64_t first_seq = 1;
  EXPECT_EQ(service.floor_for("inst-1"), 0u);
  const EventRecord overflow = service.publish("inst-1", "a", "overflow");
  EXPECT_EQ(overflow.seq, EventService::kRingCapacity + 1);
  EXPECT_EQ(service.size(), EventService::kRingCapacity);
  EXPECT_EQ(service.floor_for("inst-1"), first_seq + 1);
  EXPECT_FALSE(service.cursor_valid("inst-1", first_seq));
  EXPECT_TRUE(service.cursor_valid("inst-1", first_seq + 1));
  EXPECT_EQ(service.subscribe("inst-1", "", first_seq), "");
  const std::vector<EventRecord> batch = service.since("inst-1", first_seq, 10);
  EXPECT_TRUE(batch.empty());
  service.set_floor("inst-1", 0);
  EXPECT_EQ(service.floor_for("inst-1"), first_seq + 1);
}

TEST(ControlEventTest, HardBackpressureRecoversAfterLargeBacklog) {
  EventService service(100, 1000);
  for (std::size_t index = 0; index < 2000; ++index) {
    service.publish("inst-1", "a", std::to_string(index));
  }
  const std::string id = service.subscribe("inst-1", "", 0);
  ASSERT_FALSE(id.empty());
  gcp::Backpressure pressure = gcp::Backpressure::none;
  std::size_t total = 0;
  for (std::size_t round = 0; round < 100; ++round) {
    const std::vector<EventRecord> batch = service.poll(id, 20, &pressure);
    ASSERT_FALSE(batch.empty()) << "round " << round;
    total += batch.size();
  }
  EXPECT_EQ(total, 2000u);
  EXPECT_EQ(service.pending_for(id), 0u);
  EXPECT_TRUE(service.poll(id, 20, &pressure).empty());
  EXPECT_EQ(pressure, gcp::Backpressure::none);
}

TEST(ControlEventTest, SinceAndFloorExpiresCursor) {
  EventService service;
  service.publish("inst-1", "a", "1");
  service.publish("inst-1", "a", "2");
  const std::vector<EventRecord> batch = service.since("inst-1", 1, 10);
  ASSERT_EQ(batch.size(), 1u);
  EXPECT_EQ(batch[0].seq, 2u);
  service.set_floor("inst-1", 2);
  EXPECT_FALSE(service.cursor_valid("inst-1", 1));
  EXPECT_TRUE(service.cursor_valid("inst-1", 2));
  EXPECT_EQ(service.subscribe("inst-1", "", 1), "");
  service.clear();
  EXPECT_EQ(service.next_seq(), 1u);
}
TEST(RequestLedgerTest, InflightCapacityBackpressureAndTtlReclaim) {
  RequestLedger ledger;
  const LedgerOwner owner{7, "inst-1", 1};
  for (std::size_t index = 0; index < RequestLedger::kRequestLimit; ++index) {
    ASSERT_TRUE(ledger.register_inflight(
        owner, "req-" + std::to_string(index), 1000));
  }
  EXPECT_EQ(ledger.inflight_count(owner), RequestLedger::kRequestLimit);
  EXPECT_FALSE(ledger.register_inflight(owner, "overflow", 1000));
  EXPECT_TRUE(ledger.register_inflight(
      owner, "reclaimed", 1000 + RequestLedger::kTtlMs));
  EXPECT_EQ(ledger.inflight_count(owner), 1u);
}

TEST(RequestLedgerTest, SubscriptionLimitAndCloseConnectionReleasesAll) {
  RequestLedger ledger;
  const LedgerOwner owner{9, "inst-1", 2};
  for (std::size_t index = 0; index < RequestLedger::kSubscriptionLimit;
       ++index) {
    LedgerSubscription subscription;
    subscription.id = "sub-" + std::to_string(index);
    subscription.owner = owner;
    ASSERT_TRUE(ledger.subscribe(owner, subscription));
  }
  LedgerSubscription extra;
  extra.id = "sub-extra";
  extra.owner = owner;
  EXPECT_FALSE(ledger.subscribe(owner, extra));
  EXPECT_EQ(ledger.subscription_count_any(), RequestLedger::kSubscriptionLimit);
  EXPECT_NE(ledger.subscription("sub-0"), nullptr);
  EXPECT_GT(ledger.close_connection(9), 0u);
  EXPECT_EQ(ledger.subscription_count_any(), 0u);
  EXPECT_EQ(ledger.subscription("sub-0"), nullptr);
  EXPECT_EQ(ledger.partition_count(), 0u);
  LedgerSubscription again;
  again.id = "sub-0";
  again.owner = owner;
  EXPECT_TRUE(ledger.subscribe(owner, again));
  EXPECT_EQ(ledger.subscription_count(owner), 1u);
}

TEST(RequestLedgerTest, TenThousandRequestsStayBounded) {
  RequestLedger ledger;
  const LedgerOwner owner{11, "inst-1", 1};
  std::int64_t now = 1000;
  for (std::size_t index = 0; index < 10000; ++index) {
    const std::string id = "r" + std::to_string(index);
    ASSERT_TRUE(ledger.register_inflight(owner, id, now));
    ASSERT_TRUE(ledger.complete(owner, id, now));
    now += 1;
  }
  EXPECT_EQ(ledger.inflight_count(owner), 0u);
  EXPECT_LE(ledger.written_count_any(), RequestLedger::kRequestLimit);
  EXPECT_TRUE(ledger.was_written(owner, "r9999", now));
}

TEST(ControlEventTest, SubscriptionDoesNotSurviveDisconnectAndResubscribe) {
  RequestLedger ledger;
  EventService service;
  service.set_ledger(&ledger);
  service.publish("inst-1", "task.updated", "1");
  const LedgerOwner owner{21, "inst-1", 1};
  const std::string first = service.subscribe("inst-1", "", 0, owner);
  ASSERT_FALSE(first.empty());
  EXPECT_EQ(service.pending_for(first), 1u);
  EXPECT_GT(ledger.close_connection(21), 0u);
  EXPECT_TRUE(service.poll(first, 10).empty());
  EXPECT_FALSE(service.unsubscribe(first));
  const std::string second = service.subscribe("inst-1", "", 0, owner);
  ASSERT_FALSE(second.empty());
  EXPECT_NE(second, first);
  EXPECT_EQ(service.pending_for(second), 1u);
}

} // namespace
