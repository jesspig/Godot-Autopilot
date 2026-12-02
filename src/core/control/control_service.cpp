#include "core/control/control_service.hpp"

namespace gda {
namespace control {

ControlService::ControlService()
    : risk_probe_(&catalog_),
      invocation_(InvocationDeps{&clock_, &export_probe_, &risk_probe_, nullptr,
                                 nullptr, &confirmation_, &catalog_, &jobs_,
                                 true, 60000}) {
  events_.set_ledger(&ledger_);
  invocation_.set_ledger(&ledger_);
}

RequestLedger &ControlService::ledger() { return ledger_; }

const RequestLedger &ControlService::ledger() const { return ledger_; }

ConfirmationService &ControlService::confirmation() { return confirmation_; }

const ConfirmationService &ControlService::confirmation() const {
  return confirmation_;
}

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

} // namespace control
} // namespace gda
