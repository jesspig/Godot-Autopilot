#include <chrono>

#include "core/control/control_service.hpp"
#include "core/control/invocation_service.hpp"

namespace gda {
namespace control {

std::int64_t SystemClock::now_ms() const {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

bool ExportGuardProbe::exporting() const { return false; }

ControlService::ControlService()
    : risk_probe_(&catalog_),
      invocation_(InvocationDeps{&clock_, &export_probe_, &risk_probe_, nullptr,
                                 nullptr, &catalog_, &jobs_, true}) {
  events_.set_ledger(&ledger_);
  invocation_.set_ledger(&ledger_);
}

RequestLedger &ControlService::ledger() { return ledger_; }

const RequestLedger &ControlService::ledger() const { return ledger_; }

CatalogService &ControlService::catalog() { return catalog_; }

const CatalogService &ControlService::catalog() const { return catalog_; }

JobService &ControlService::jobs() { return jobs_; }

const JobService &ControlService::jobs() const { return jobs_; }

EventService &ControlService::events() { return events_; }

const EventService &ControlService::events() const { return events_; }

TraceService &ControlService::trace() { return trace_; }

const TraceService &ControlService::trace() const { return trace_; }

InvocationService &ControlService::invocation() { return invocation_; }

const InvocationService &ControlService::invocation() const {
  return invocation_;
}

CatalogRiskProbe::CatalogRiskProbe(const CatalogService *catalog)
    : catalog_(catalog) {}

bool CatalogRiskProbe::high_risk(const std::string &tool) const {
  if (catalog_ == nullptr) {
    return false;
  }
  const std::optional<CatalogEntry> entry = catalog_->describe(tool);
  return entry.has_value() && entry->high_risk;
}

InvocationService::InvocationService(InvocationDeps deps)
    : deps_(deps), ledger_(deps.ledger) {}

void InvocationService::set_sink(InvocationSink *sink) { deps_.sink = sink; }

InvocationResult InvocationService::invoke(const InvocationRequest &request) {
  if (deps_.sink == nullptr) {
    InvocationResult result;
    result.status = gcp::Status::error;
    result.error = gcp::ErrorCode::result_unknown;
    result.error_message = "no dispatch sink";
    return result;
  }
  return deps_.sink->dispatch(request);
}

InvocationResult InvocationService::cancel(const std::string &instance_id,
                                           std::int64_t generation,
                                           const std::string &task_id) {
  (void)instance_id;
  (void)generation;
  InvocationResult result;
  result.status = gcp::Status::error;
  result.error = gcp::ErrorCode::task_not_found;
  result.error_message = task_id;
  return result;
}

void InvocationService::set_ledger(RequestLedger *ledger) { ledger_ = ledger; }

RequestLedger &InvocationService::ledger() {
  return ledger_ == nullptr ? owned_ledger_ : *ledger_;
}

} // namespace control
} // namespace gda
