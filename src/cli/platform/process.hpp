#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gda {
namespace cli {
namespace platform {

enum class TerminationOutcome { AlreadyExited, Terminated, Failed };

struct ProcessLaunch {
  std::string executable;
  std::vector<std::string> arguments;
  std::string working_directory;
  std::string log_path;
  std::vector<std::pair<std::string, std::string>> environment;
};

struct ProcessStart {
  bool started = false;
  std::int64_t pid = 0;
  std::string error;
};

struct StopRequest {
  bool requested = false;
  std::string detail;
};

struct Termination {
  TerminationOutcome outcome = TerminationOutcome::Failed;
  std::string detail;
};

ProcessStart process_launch(const ProcessLaunch& launch);
std::int64_t process_current_pid();
std::int64_t process_parent_pid();
bool process_is_alive(std::int64_t pid);
bool process_start_time_millis(std::int64_t pid, std::int64_t& epoch_millis);
void process_reap(std::int64_t pid);
bool process_wait_for(std::int64_t pid, int timeout_millis, int& exit_code);
bool process_executable_path(std::string& out);
Termination process_terminate(std::int64_t pid, bool graceful);
StopRequest process_request_graceful_stop(std::int64_t pid);
StopRequest process_request_force_stop(std::int64_t pid);
std::string process_manual_kill_command(std::int64_t pid);
std::string process_termination_note(TerminationOutcome outcome, std::int64_t pid);

}  // namespace platform
}  // namespace cli
}  // namespace gda
