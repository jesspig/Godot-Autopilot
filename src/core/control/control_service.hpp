#pragma once

#include "core/control/catalog_service.hpp"
#include "core/control/request_ledger.hpp"
#include "core/control/event_service.hpp"
#include "core/control/invocation_service.hpp"
#include "core/control/job_service.hpp"
#include "core/control/trace_service.hpp"

namespace gda {
namespace control {

inline JobService *&active_job_service_slot() {
  static JobService *instance = nullptr;
  return instance;
}

inline JobService *active_job_service() { return active_job_service_slot(); }

class ControlService {
public:
  ControlService();
  ~ControlService() {
    if (active_job_service_slot() == &jobs_) {
      active_job_service_slot() = previous_jobs_;
    }
  }

  RequestLedger &ledger();
  const RequestLedger &ledger() const;

  CatalogService &catalog();
  const CatalogService &catalog() const;
  JobService &jobs();
  const JobService &jobs() const;
  EventService &events();
  const EventService &events() const;
  TraceService &trace();
  const TraceService &trace() const;
  InvocationService &invocation();
  const InvocationService &invocation() const;

private:
  RequestLedger ledger_;
  CatalogService catalog_;
  SystemClock clock_;
  ExportGuardProbe export_probe_;
  CatalogRiskProbe risk_probe_;
  JobService jobs_;
  EventService events_;
  TraceService trace_;
  InvocationService invocation_;
  JobService *previous_jobs_ = nullptr;
};


} // namespace control
} // namespace gda
