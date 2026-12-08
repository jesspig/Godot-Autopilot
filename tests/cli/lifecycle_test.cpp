#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "app/commands/context.hpp"
#include "app/commands/lifecycle.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/store/registry.hpp"
#include "spec/parse_options.hpp"

namespace {

using gda::cli::app::CommandContext;

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) {
    return gda::cli::platform::path_absolute(configured);
  }
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_absolute(gda::cli::platform::path_join(current, "gda_test_tmp"));
}

std::string helper_path() {
  std::string executable;
  if (!gda::cli::platform::process_executable_path(executable)) return std::string();
  const std::string name = std::string("gda_cli_process_helper") +
                           (gda::cli::platform::path_separator() == '\\' ? ".exe" : "");
  return gda::cli::platform::path_join(gda::cli::platform::path_parent(executable), name);
}

class LifecycleTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = gda::cli::platform::path_join(
        temp_root(), "gda-life-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
                         std::to_string(gda::cli::platform::clock_now_millis()));
    project_ = gda::cli::platform::path_join(root_, "project");
    cli_home_ = gda::cli::platform::path_join(root_, "cli");
    std::string error;
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(project_, error)) << error;
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(cli_home_, error)) << error;
  }

  void TearDown() override {
    for (const std::int64_t pid : spawned_) gda::cli::platform::process_terminate(pid, false);
    std::string error;
    gda::cli::platform::fs_remove_tree(root_, error);
  }

  std::int64_t spawn_helper(const std::vector<std::string>& arguments) {
    gda::cli::platform::ProcessLaunch launch;
    launch.executable = helper_path();
    launch.arguments = arguments;
    const gda::cli::platform::ProcessStart started = gda::cli::platform::process_launch(launch);
    EXPECT_TRUE(started.started) << started.error;
    if (started.started) spawned_.push_back(started.pid);
    return started.pid;
  }

  void write_registry_entry(const std::int64_t pid, bool headless) {
    gda::cli::services::store::RegistryData data;
    std::string error;
    ASSERT_EQ(gda::cli::services::store::registry_load(cli_home_, data, error),
              gda::cli::services::store::RegistryStatus::kOk);
    gda::cli::services::store::RegistryEntry entry;
    entry.id = "p" + std::to_string(pid);
    entry.project = project_;
    entry.project_path = project_;
    entry.port = 7001;
    entry.instance_port = 7001;
    entry.pid = pid;
    entry.started_at = gda::cli::platform::clock_format_iso_millis(gda::cli::platform::clock_now_millis());
    entry.headless = headless;
    entry.godot = helper_path();
    entry.log = gda::cli::platform::path_join(cli_home_, "logs/editor.log");
    entry.raw = gda::cli::model::JsonValue::object();
    data.instances.push_back(entry);
    ASSERT_EQ(gda::cli::services::store::registry_save(cli_home_, data, error),
              gda::cli::services::store::RegistryStatus::kOk)
        << error;
  }

  CommandContext context(std::initializer_list<const char*> argv) {
    std::vector<std::string> args;
    for (const char* item : argv) args.push_back(item);
    gda::cli::spec::ParseFailure failure;
    gda::cli::spec::parse_global_options(args, options_, failure);
    CommandContext context;
    context.options = &options_;
    context.cwd = project_;
    context.plugin_root = gda::cli::platform::path_join(root_, ".godot-autopilot");
    context.cli_home = cli_home_;
    return context;
  }

  std::string root_;
  std::string project_;
  std::string cli_home_;
  std::vector<std::int64_t> spawned_;
  gda::cli::spec::OptionsView options_;
};

}  // namespace

TEST_F(LifecycleTest, StopAndRestartRequireASelector) {
  EXPECT_EQ(gda::cli::app::stop_editor(context({})), 3);
  EXPECT_EQ(gda::cli::app::restart_editor(context({})), 3);
}

TEST_F(LifecycleTest, ForceStopKillsTheInstanceAndRemovesTheEntry) {
  const std::int64_t pid = spawn_helper({"sleep", "30000"});
  ASSERT_GT(pid, 0);
  write_registry_entry(pid, false);
  const std::string id_flag = "--id=p" + std::to_string(pid);
  EXPECT_EQ(gda::cli::app::stop_editor(context({id_flag.c_str(), "--force-stop", "--wait=5"})), 0);
  EXPECT_FALSE(gda::cli::platform::process_is_alive(pid));
  gda::cli::services::store::RegistryData data;
  std::string error;
  ASSERT_EQ(gda::cli::services::store::registry_load(cli_home_, data, error),
            gda::cli::services::store::RegistryStatus::kOk);
  EXPECT_TRUE(data.instances.empty());
}

TEST_F(LifecycleTest, GracefulStopKeepsTheEntryWhenItCannotSignal) {
  const std::int64_t pid = spawn_helper({"sleep", "30000"});
  ASSERT_GT(pid, 0);
  write_registry_entry(pid, false);
  const std::string id_flag = "--id=p" + std::to_string(pid);
  const int code = gda::cli::app::stop_editor(context({id_flag.c_str(), "--wait=1"}));
  if (gda::cli::platform::path_separator() == '\\') {
    EXPECT_EQ(code, 2);
    EXPECT_TRUE(gda::cli::platform::process_is_alive(pid));
    gda::cli::services::store::RegistryData data;
    std::string error;
    ASSERT_EQ(gda::cli::services::store::registry_load(cli_home_, data, error),
              gda::cli::services::store::RegistryStatus::kOk);
    EXPECT_EQ(data.instances.size(), 1u);
  } else {
    EXPECT_EQ(code, 0);
  }
}

TEST_F(LifecycleTest, StartRollsBackWhenReadinessNeverArrives) {
  const std::string godot_flag = "--godot=" + helper_path();
  const int code =
      gda::cli::app::start_editor(context({godot_flag.c_str(), "--no-import", "--wait=1"}), {});
  EXPECT_EQ(code, 2);
  gda::cli::services::store::RegistryData data;
  std::string error;
  ASSERT_EQ(gda::cli::services::store::registry_load(cli_home_, data, error),
            gda::cli::services::store::RegistryStatus::kOk);
  EXPECT_TRUE(data.instances.empty());
  std::vector<std::string> files;
  ASSERT_TRUE(gda::cli::platform::fs_list_directory(gda::cli::platform::path_join(cli_home_, "logs"), files, error));
  for (const std::string& name : files) {
    EXPECT_EQ(name.find(".pending-"), std::string::npos);
  }
}

TEST_F(LifecycleTest, StartWithoutWaitingRegistersTheInstance) {
  const std::string godot_flag = "--godot=" + helper_path();
  const int code =
      gda::cli::app::start_editor(context({godot_flag.c_str(), "--no-import", "--wait=0"}), {});
  EXPECT_EQ(code, 0);
  gda::cli::services::store::RegistryData data;
  std::string error;
  ASSERT_EQ(gda::cli::services::store::registry_load(cli_home_, data, error),
            gda::cli::services::store::RegistryStatus::kOk);
  ASSERT_EQ(data.instances.size(), 1u);
  EXPECT_GT(data.instances[0].pid, 0);
  EXPECT_EQ(data.instances[0].project, gda::cli::platform::path_absolute(project_));
  spawned_.push_back(data.instances[0].pid);
}

TEST_F(LifecycleTest, StartRejectsASecondInstanceForTheSameProject) {
  const std::int64_t pid = spawn_helper({"sleep", "30000"});
  ASSERT_GT(pid, 0);
  write_registry_entry(pid, true);
  const std::string godot_flag = "--godot=" + helper_path();
  EXPECT_EQ(gda::cli::app::start_editor(context({godot_flag.c_str(), "--no-import", "--wait=0"}), {}), 2);
  gda::cli::services::store::RegistryData data;
  std::string error;
  ASSERT_EQ(gda::cli::services::store::registry_load(cli_home_, data, error),
            gda::cli::services::store::RegistryStatus::kOk);
  EXPECT_EQ(data.instances.size(), 1u);
}
