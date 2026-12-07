#include "platform/process.hpp"

#include "platform/platform.hpp"

namespace gda {
namespace cli {
namespace platform {
namespace {

constexpr std::int64_t kTerminateConfirmMillis = 2000;
constexpr std::int64_t kTerminatePollMillis = 100;

}  // namespace

Termination process_terminate(std::int64_t pid, bool graceful) {
  Termination result;
  if (pid <= 0) {
    result.outcome = TerminationOutcome::AlreadyExited;
    result.detail = "invalid pid " + std::to_string(pid);
    return result;
  }
  if (!process_is_alive(pid)) {
    process_reap(pid);
    result.outcome = TerminationOutcome::AlreadyExited;
    return result;
  }
  const StopRequest request = graceful ? process_request_graceful_stop(pid) : process_request_force_stop(pid);
  result.detail = request.detail;
  if (!request.requested) {
    result.outcome = TerminationOutcome::Failed;
    return result;
  }
  const std::int64_t deadline = clock_monotonic_millis() + kTerminateConfirmMillis;
  for (;;) {
    if (!process_is_alive(pid)) {
      process_reap(pid);
      result.outcome = TerminationOutcome::Terminated;
      return result;
    }
    if (clock_monotonic_millis() >= deadline) {
      result.outcome = TerminationOutcome::Failed;
      return result;
    }
    sleep_millis(kTerminatePollMillis);
  }
}

std::string process_termination_note(TerminationOutcome outcome, std::int64_t pid) {
  switch (outcome) {
    case TerminationOutcome::AlreadyExited:
      return "the editor process (pid " + std::to_string(pid) + ") had already exited";
    case TerminationOutcome::Terminated:
      return "the editor process (pid " + std::to_string(pid) + ") was terminated";
    case TerminationOutcome::Failed:
      break;
  }
  return "the editor process (pid " + std::to_string(pid) +
         ") could not be terminated, stop it manually: " + process_manual_kill_command(pid);
}

}  // namespace platform
}  // namespace cli
}  // namespace gda
