#include <gtest/gtest.h>

#include <cstdint>
#include <string>

#include "core/control/confirmation_service.hpp"
#include "core/control/control_types.hpp"
#include "core/protocol/gcp_envelope.hpp"
#include "support/control_fixture.hpp"

namespace {

using namespace gda::control;
using namespace gda::control::fixture;
namespace gcp = gda::gcp;

TEST(ControlConfirmationTest, IssueCarriesDigestTtlAndNonce) {
  ConfirmationService service(60000);
  const gcp::Params params = fixture::sample_params();
  const gcp::Challenge challenge = service.issue("req-1", params, 1000);
  EXPECT_EQ(challenge.ttl_ms, 60000);
  EXPECT_EQ(challenge.issued_at_ms, 1000);
  EXPECT_EQ(challenge.nonce, "nonce-1");
  EXPECT_EQ(challenge.param_digest,
            gcp::param_digest(normalize_params(params)));
  EXPECT_EQ(service.pending_count(), 1u);
  EXPECT_TRUE(service.has_pending("req-1"));
  ASSERT_NE(service.find("req-1"), nullptr);
  EXPECT_EQ(service.find("req-1")->nonce, "nonce-1");
  EXPECT_EQ(service.issue("req-2", params, 1000, "custom").nonce, "custom");
  EXPECT_EQ(service.next_nonce(), "nonce-2");
}

TEST(ControlConfirmationTest, AcceptRequiresFreshMatchingParamsAndNonce) {
  ConfirmationService service(100);
  const gcp::Params params = fixture::sample_params();
  const gcp::Challenge challenge = service.issue("r", params, 1000);
  const gcp::Params reordered{{"a", "1"}, {"b", "2"}};
  EXPECT_EQ(service.accept("r", reordered, "", 1050).decision,
            ConfirmDecision::nonce_mismatch);
  EXPECT_TRUE(service.has_pending("r"));
  EXPECT_EQ(service.accept("r", reordered, "wrong", 1050).decision,
            ConfirmDecision::nonce_mismatch);
  EXPECT_EQ(service.accept("r", reordered, challenge.nonce, 1050).decision,
            ConfirmDecision::accepted);
  EXPECT_EQ(service.pending_count(), 0u);
  EXPECT_EQ(service.accept("r", reordered, challenge.nonce, 1051).decision,
            ConfirmDecision::already_resolved);

  service.issue("r2", params, 1000, "nonce-3");
  EXPECT_EQ(service.accept("r2", gcp::Params{{"a", "9"}}, "nonce-3", 1050)
                .decision,
            ConfirmDecision::digest_mismatch);
  EXPECT_FALSE(service.has_pending("r2"));
  EXPECT_EQ(service.accept("r2", reordered, "nonce-3", 1050).decision,
            ConfirmDecision::already_resolved);

  service.issue("r3", params, 1000, "nonce-4");
  EXPECT_EQ(service.accept("r3", reordered, "nonce-4", 1100).decision,
            ConfirmDecision::expired);
  EXPECT_FALSE(service.has_pending("r3"));
}

TEST(ControlConfirmationTest, DeclineAndExpirePrunePending) {
  ConfirmationService service(50);
  service.issue("r1", fixture::sample_params(), 1000);
  EXPECT_EQ(service.decline("r1").decision, ConfirmDecision::declined);
  EXPECT_EQ(service.decline("r1").decision,
            ConfirmDecision::already_resolved);
  service.issue("r2", fixture::sample_params(), 1000);
  service.issue("r3", fixture::sample_params(), 2000);
  EXPECT_EQ(service.expire(2000), 1u);
  EXPECT_EQ(service.pending_count(), 1u);
  EXPECT_TRUE(service.has_pending("r3"));
  service.set_default_ttl_ms(10);
  EXPECT_EQ(service.default_ttl_ms(), 10);
  service.clear();
  EXPECT_EQ(service.pending_count(), 0u);
}

TEST(ControlConfirmationTest, ResolvedEntriesReclaimedByTtl) {
  ConfirmationService service(60000);
  EXPECT_EQ(service.resolved_ttl_ms(), 60000);
  EXPECT_EQ(service.resolved_capacity(), 4096u);
  service.set_resolved_ttl_ms(40);
  EXPECT_EQ(service.resolved_ttl_ms(), 40);
  service.set_resolved_ttl_ms(60000);

  const gcp::Params params = fixture::sample_params();
  service.issue("r1", params, 1000, "nonce-r1");
  EXPECT_EQ(service.accept("r1", params, "nonce-r1", 1010).decision,
            ConfirmDecision::accepted);
  EXPECT_EQ(service.resolved_count(), 1u);
  EXPECT_EQ(service.accept("r1", params, "nonce-r1", 1011).decision,
            ConfirmDecision::already_resolved);

  EXPECT_EQ(service.prune_resolved(61009), 0u);
  EXPECT_EQ(service.prune_resolved(61010), 1u);
  EXPECT_EQ(service.resolved_count(), 0u);
  EXPECT_EQ(service.accept("r1", params, "nonce-r1", 61012).decision,
            ConfirmDecision::not_found);
}

TEST(ControlConfirmationTest, ResolvedEntriesRespectCapacityCap) {
  ConfirmationService service(60000);
  EXPECT_EQ(service.resolved_capacity(), 4096u);
  service.set_resolved_capacity(2);
  EXPECT_EQ(service.resolved_capacity(), 2u);

  const gcp::Params params = fixture::sample_params();
  for (int index = 0; index < 3; ++index) {
    const std::string request_id = "r" + std::to_string(index);
    const std::string nonce = "nonce-" + std::to_string(index);
    service.issue(request_id, params, 1000 + index, nonce);
    EXPECT_EQ(service.accept(request_id, params, nonce, 1001 + index).decision,
              ConfirmDecision::accepted);
  }
  EXPECT_EQ(service.resolved_count(), 2u);
  EXPECT_EQ(service.accept("r0", params, "nonce-0", 1010).decision,
            ConfirmDecision::not_found);
  EXPECT_EQ(service.accept("r1", params, "nonce-1", 1010).decision,
            ConfirmDecision::already_resolved);
  EXPECT_EQ(service.accept("r2", params, "nonce-2", 1010).decision,
            ConfirmDecision::already_resolved);
}

} // namespace
