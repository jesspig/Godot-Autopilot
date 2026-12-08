#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "platform/platform.hpp"
#include "platform/process.hpp"

namespace {

using namespace gda::cli::platform;

std::string temp_root() {
  std::string configured;
  if (env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!fs_current_directory(current, error)) return std::string(".");
  return path_join(current, "gda_test_tmp");
}

std::string helper_path() {
  std::string executable;
  if (!process_executable_path(executable)) return std::string();
  const std::string name = std::string("gda_cli_process_helper") + (path_separator() == '\\' ? ".exe" : "");
  return path_join(path_parent(executable), name);
}

bool wait_until_dead(std::int64_t pid, std::int64_t timeout_millis) {
  const std::int64_t deadline = clock_monotonic_millis() + timeout_millis;
  while (process_is_alive(pid)) {
    if (clock_monotonic_millis() >= deadline) return false;
    sleep_millis(25);
  }
  return true;
}

bool wait_for_text(const std::string& path, const std::string& needle, std::int64_t timeout_millis) {
  const std::int64_t deadline = clock_monotonic_millis() + timeout_millis;
  for (;;) {
    std::string content;
    std::string error;
    if (fs_read_file(path, content, error) && content.find(needle) != std::string::npos) return true;
    if (clock_monotonic_millis() >= deadline) return false;
    sleep_millis(25);
  }
}

class ProcessTest : public ::testing::Test {
 protected:
  void SetUp() override { ASSERT_FALSE(helper().empty()) << "cannot locate the process helper binary"; }

  void TearDown() override {
    for (const std::int64_t pid : spawned_) process_terminate(pid, false);
    spawned_.clear();
  }

  static const std::string& helper() {
    static const std::string path = helper_path();
    return path;
  }

  ProcessStart launch(const std::vector<std::string>& arguments, const std::string& log_path = std::string(),
                      const std::vector<std::pair<std::string, std::string>>& environment = {}) {
    ProcessLaunch request;
    request.executable = helper();
    request.arguments = arguments;
    request.log_path = log_path;
    request.environment = environment;
    const ProcessStart started = process_launch(request);
    if (started.started) spawned_.push_back(started.pid);
    return started;
  }

 private:
  std::vector<std::int64_t> spawned_;
};

TEST_F(ProcessTest, LaunchesAndReportsALiveProcess) {
  const ProcessStart started = launch({"sleep", "30000"});
  ASSERT_TRUE(started.started) << started.error;
  EXPECT_GT(started.pid, 0);
  EXPECT_TRUE(process_is_alive(started.pid));

  std::int64_t start_time = 0;
  ASSERT_TRUE(process_start_time_millis(started.pid, start_time));
  EXPECT_GT(start_time, 946684800000LL);
  EXPECT_LE(start_time, clock_now_millis() + 1000);
  std::int64_t repeated = 0;
  ASSERT_TRUE(process_start_time_millis(started.pid, repeated));
  EXPECT_EQ(repeated, start_time);

  const Termination termination = process_terminate(started.pid, false);
  EXPECT_EQ(termination.outcome, TerminationOutcome::Terminated) << termination.detail;
  EXPECT_TRUE(wait_until_dead(started.pid, 5000));
}

TEST_F(ProcessTest, ReportsAlreadyExitedForAFinishedProcess) {
  const ProcessStart started = launch({"exit", "0"});
  ASSERT_TRUE(started.started) << started.error;
  ASSERT_TRUE(wait_until_dead(started.pid, 10000));
  EXPECT_FALSE(process_is_alive(started.pid));
  const Termination termination = process_terminate(started.pid, false);
  EXPECT_EQ(termination.outcome, TerminationOutcome::AlreadyExited);
  EXPECT_EQ(process_terminate(started.pid, true).outcome, TerminationOutcome::AlreadyExited);
  std::int64_t start_time = 0;
  EXPECT_FALSE(process_start_time_millis(started.pid, start_time));
}

TEST_F(ProcessTest, TreatsReapedChildPidAsDead) {
  const std::int64_t dead_pid = 2147483646LL;
  EXPECT_FALSE(process_is_alive(dead_pid));
  std::int64_t start_time = 0;
  EXPECT_FALSE(process_start_time_millis(dead_pid, start_time));
}

TEST_F(ProcessTest, GracefulStopDependsOnThePlatformMechanism) {
  std::string error;
  const std::string directory = path_join(temp_root(), "gda-cli-graceful-" + std::to_string(clock_now_millis()));
  ASSERT_TRUE(fs_make_directories(directory, error)) << error;

  const std::string tolerant_log = path_join(directory, "tolerant.log");
  const ProcessStart tolerant = launch({"print-sleep", "helper-ready", "30000", "ignore-term"}, tolerant_log);
  ASSERT_TRUE(tolerant.started) << tolerant.error;
  ASSERT_TRUE(wait_for_text(tolerant_log, "helper-ready", 10000));
  const Termination refused = process_terminate(tolerant.pid, true);
  EXPECT_EQ(refused.outcome, TerminationOutcome::Failed);
  EXPECT_FALSE(refused.detail.empty());
  EXPECT_FALSE(wait_until_dead(tolerant.pid, 5000));
  EXPECT_EQ(process_terminate(tolerant.pid, false).outcome, TerminationOutcome::Terminated);

  const std::string cooperative_log = path_join(directory, "cooperative.log");
  const ProcessStart cooperative = launch({"print-sleep", "helper-ready", "30000"}, cooperative_log);
  ASSERT_TRUE(cooperative.started) << cooperative.error;
  ASSERT_TRUE(wait_for_text(cooperative_log, "helper-ready", 10000));
  const Termination graceful = process_terminate(cooperative.pid, true);
  if (path_separator() == '/') {
    EXPECT_EQ(graceful.outcome, TerminationOutcome::Terminated) << graceful.detail;
  } else {
    EXPECT_EQ(graceful.outcome, TerminationOutcome::Failed) << graceful.detail;
    EXPECT_EQ(process_terminate(cooperative.pid, false).outcome, TerminationOutcome::Terminated);
  }
  ASSERT_TRUE(fs_remove_tree(directory, error)) << error;
}

TEST_F(ProcessTest, RedirectsStandardStreamsToTheLogFile) {
  std::string error;
  const std::string directory = path_join(temp_root(), "gda-cli-process-" + std::to_string(clock_now_millis()));
  ASSERT_TRUE(fs_make_directories(directory, error)) << error;
  const std::string log_path = path_join(directory, "child.log");
  const ProcessStart started = launch({"print-sleep", "helper-ready", "30000"}, log_path);
  ASSERT_TRUE(started.started) << started.error;
  EXPECT_TRUE(wait_for_text(log_path, "helper-ready", 10000));
  EXPECT_EQ(process_terminate(started.pid, false).outcome, TerminationOutcome::Terminated);
  ASSERT_TRUE(fs_remove_tree(directory, error)) << error;
}

TEST_F(ProcessTest, RejectsAMissingExecutable) {
  ProcessLaunch request;
  request.executable = path_join(temp_root(), "gda-cli-missing-helper");
  const ProcessStart started = process_launch(request);
  EXPECT_FALSE(started.started);
  EXPECT_EQ(started.pid, 0);
  EXPECT_FALSE(started.error.empty());
}

TEST_F(ProcessTest, LaunchesWithAnEmptySearchPath) {
  std::string original;
  const bool had_path = env_get("PATH", original);
  ASSERT_TRUE(env_set("PATH", ""));
  const ProcessStart started = launch({"sleep", "30000"});
  if (had_path) {
    EXPECT_TRUE(env_set("PATH", original));
  } else {
    EXPECT_TRUE(env_set("PATH", ""));
  }
  ASSERT_TRUE(started.started) << started.error;
  EXPECT_TRUE(process_is_alive(started.pid));
  EXPECT_EQ(process_terminate(started.pid, false).outcome, TerminationOutcome::Terminated);
}

TEST_F(ProcessTest, TenStartStopRoundsLeaveNoOrphans) {
  for (int round = 0; round < 10; ++round) {
    const ProcessStart started = launch({"sleep", "30000"});
    ASSERT_TRUE(started.started) << "round " << round << ": " << started.error;
    ASSERT_TRUE(process_is_alive(started.pid)) << "round " << round;
    const Termination termination = process_terminate(started.pid, false);
    ASSERT_EQ(termination.outcome, TerminationOutcome::Terminated) << "round " << round << ": " << termination.detail;
    ASSERT_TRUE(wait_until_dead(started.pid, 5000)) << "round " << round;
    ASSERT_FALSE(process_is_alive(started.pid)) << "round " << round;
  }
}

TEST(ProcessText, MatchesTheFrozenWording) {
  EXPECT_EQ(process_termination_note(TerminationOutcome::AlreadyExited, 42),
            "the editor process (pid 42) had already exited");
  EXPECT_EQ(process_termination_note(TerminationOutcome::Terminated, 42),
            "the editor process (pid 42) was terminated");
  const std::string manual =
      path_separator() == '\\' ? "taskkill /F /T /PID 42" : "kill -9 42";
  EXPECT_EQ(process_manual_kill_command(42), manual);
  EXPECT_EQ(process_termination_note(TerminationOutcome::Failed, 42),
            "the editor process (pid 42) could not be terminated, stop it manually: " + manual);
}

TEST(ProcessIdentity, ReportsItsOwnProcess) {
  const std::int64_t own_pid = process_current_pid();
  EXPECT_GT(own_pid, 0);
  EXPECT_TRUE(process_is_alive(own_pid));
  std::int64_t own_start = 0;
  EXPECT_TRUE(process_start_time_millis(own_pid, own_start));
  EXPECT_GT(own_start, 946684800000LL);
  std::string executable;
  EXPECT_TRUE(process_executable_path(executable));
  EXPECT_FALSE(executable.empty());
  EXPECT_TRUE(path_is_absolute(executable));
  EXPECT_TRUE(fs_exists(executable));
}

}  // namespace
