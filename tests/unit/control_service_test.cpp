#include <gtest/gtest.h>

#include <string>

#include "core/control/catalog_service.hpp"
#include "core/control/control_service.hpp"
#include "core/export_guard.hpp"
#include "core/protocol/gcp_envelope.hpp"
#include "support/control_fixture.hpp"

namespace {

using namespace gda::control;
using namespace gda::control::fixture;
namespace gcp = gda::gcp;

TEST(ControlServiceTest, FacadeSharesCatalogAndConfirmationWithInvocation) {
  ControlService service;
  FakeSink sink;
  sink.result.status = gcp::Status::ok;
  sink.result.payload = "done";
  service.invocation().set_sink(&sink);

  CatalogEntry entry;
  entry.name = "scene.inspect";
  entry.description = "Inspect the scene";
  entry.category = "scene";
  entry.aliases = {"inspect_scene"};
  service.catalog().add(entry);

  const InvocationResult result =
      service.invocation().invoke(fixture::make_request("r1", "inspect_scene"));
  EXPECT_EQ(result.status, gcp::Status::ok);
  EXPECT_EQ(sink.last.tool, "scene.inspect");

  StaticRiskProbe risk;
  risk.add("project.open");
  service.invocation().set_risk_probe(&risk);
  const InvocationResult challenged =
      service.invocation().invoke(fixture::make_request("r2", "project.open"));
  EXPECT_EQ(challenged.status, gcp::Status::needs_confirmation);
  EXPECT_TRUE(service.confirmation().has_pending("r2"));
  EXPECT_EQ(challenged.confirmation.param_digest,
            gcp::param_digest(normalize_params(fixture::sample_params())));
}

TEST(ControlServiceTest, FacadeExposesJobsEventsAndTrace) {
  ControlService service;
  service.jobs().create("inst-1", 1, "task-1", 1000, 100);
  EXPECT_TRUE(service.jobs().exists(TaskKey{"inst-1", 1, "task-1"}));

  const std::string subscription =
      service.events().subscribe("inst-1", "", 0);
  ASSERT_FALSE(subscription.empty());
  const EventRecord event = service.events().publish("inst-1", "task.updated", "x");
  EXPECT_EQ(event.seq, 1u);
  EXPECT_EQ(service.events().pending_for(subscription), 1u);

  const SpanContext context = service.trace().begin(fixture::traceparent(5));
  EXPECT_EQ(service.trace().depth(), 1u);
  EXPECT_TRUE(service.trace().end(context.span_id));
  EXPECT_EQ(service.trace().depth(), 0u);
}

TEST(ControlServiceTest, ProductionDepsWireExportProbe) {
  ControlService service;
  FakeSink sink;
  sink.result.status = gcp::Status::ok;
  sink.result.payload = "done";
  service.invocation().set_sink(&sink);

  CatalogEntry high_risk;
  high_risk.name = "project.open";
  high_risk.description = "Open a project";
  high_risk.category = "project";
  high_risk.aliases = {"open_project"};
  high_risk.high_risk = true;
  service.catalog().add(high_risk);

  const InvocationResult challenged =
      service.invocation().invoke(fixture::make_request("r1", "project.open"));
  EXPECT_EQ(challenged.status, gcp::Status::needs_confirmation);
  EXPECT_EQ(sink.calls, 0);

  godot_autopilot::ExportState export_state;
  {
    godot_autopilot::ExportState::Scope scope(export_state);
    const InvocationResult blocked =
        service.invocation().invoke(fixture::make_request("r2", "scene.inspect"));
    EXPECT_EQ(blocked.status, gcp::Status::error);
    EXPECT_EQ(blocked.error, gcp::ErrorCode::export_in_progress);
    EXPECT_EQ(sink.calls, 0);
  }
  const InvocationResult allowed =
      service.invocation().invoke(fixture::make_request("r3", "scene.inspect"));
  EXPECT_EQ(allowed.status, gcp::Status::ok);
  EXPECT_EQ(sink.calls, 1);
}

TEST(ControlServiceTest, CatalogHighRiskToolRequiresConfirmationAndDispatches) {
  ControlService service;
  FakeSink sink;
  sink.result.status = gcp::Status::ok;
  sink.result.payload = "done";
  service.invocation().set_sink(&sink);

  CatalogEntry high_risk;
  high_risk.name = "project.open";
  high_risk.description = "Open a project";
  high_risk.category = "project";
  high_risk.aliases = {"open_project"};
  high_risk.high_risk = true;
  service.catalog().add(high_risk);

  const InvocationRequest request =
      fixture::make_request("r1", "open_project");
  const InvocationResult challenged = service.invocation().invoke(request);
  ASSERT_EQ(challenged.status, gcp::Status::needs_confirmation);
  EXPECT_EQ(challenged.error, gcp::ErrorCode::confirmation_required);
  EXPECT_TRUE(service.confirmation().has_pending("r1"));
  EXPECT_EQ(sink.calls, 0);

  const InvocationResult accepted = service.invocation().confirm(
      "r1", request, request.params, challenged.confirmation.nonce);
  EXPECT_EQ(accepted.status, gcp::Status::ok);
  EXPECT_EQ(sink.calls, 1);
  EXPECT_EQ(sink.last.tool, "project.open");
  const std::string *confirm = gcp::find_param(sink.last.params, "confirm");
  ASSERT_NE(confirm, nullptr);
  EXPECT_EQ(*confirm, "true");
  EXPECT_FALSE(service.confirmation().has_pending("r1"));
}

TEST(ControlServiceTest, ConfirmRejectsWhileExportingWithoutConsumingChallenge) {
  ControlService service;
  FakeSink sink;
  sink.result.status = gcp::Status::ok;
  sink.result.payload = "done";
  service.invocation().set_sink(&sink);

  CatalogEntry high_risk;
  high_risk.name = "project.open";
  high_risk.description = "Open a project";
  high_risk.category = "project";
  high_risk.high_risk = true;
  service.catalog().add(high_risk);

  const InvocationRequest request =
      fixture::make_request("r1", "project.open");
  const InvocationResult challenged = service.invocation().invoke(request);
  ASSERT_EQ(challenged.status, gcp::Status::needs_confirmation);

  godot_autopilot::ExportState export_state;
  {
    godot_autopilot::ExportState::Scope scope(export_state);
    const InvocationResult blocked = service.invocation().confirm(
        "r1", request, request.params, challenged.confirmation.nonce);
    EXPECT_EQ(blocked.status, gcp::Status::error);
    EXPECT_EQ(blocked.error, gcp::ErrorCode::export_in_progress);
    EXPECT_TRUE(service.confirmation().has_pending("r1"));
    EXPECT_EQ(sink.calls, 0);
  }
  const InvocationResult accepted = service.invocation().confirm(
      "r1", request, request.params, challenged.confirmation.nonce);
  EXPECT_EQ(accepted.status, gcp::Status::ok);
  EXPECT_EQ(sink.calls, 1);
}

TEST(ControlServiceTest, CatalogRiskProbeAliasAndUnknown) {
  ControlService service;
  CatalogEntry high_risk;
  high_risk.name = "project.open";
  high_risk.description = "Open a project";
  high_risk.category = "project";
  high_risk.aliases = {"open_project"};
  high_risk.high_risk = true;
  service.catalog().add(high_risk);

  CatalogRiskProbe probe(&service.catalog());
  EXPECT_TRUE(probe.high_risk("project.open"));
  EXPECT_TRUE(probe.high_risk("open_project"));
  EXPECT_FALSE(probe.high_risk("scene.inspect"));
  EXPECT_FALSE(probe.high_risk(""));
}

} // namespace