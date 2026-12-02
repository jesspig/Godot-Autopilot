#include "util/persistence_integrity.hpp"
#include "core/storage/instance_registry.hpp"
#include "support/test_temp.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>

using godot_autopilot::persistence::is_false_confirmation;
using godot_autopilot::persistence::persistence_state;
using godot_autopilot::persistence::PersistenceState;

TEST(PersistenceIntegrityTest, MemoryOnlyIsAFalseConfirmation) {
  const auto applied = persistence_state(true, true);
  EXPECT_EQ(applied, PersistenceState::kPersisted);
  EXPECT_FALSE(is_false_confirmation(applied));

  const auto memory_only = persistence_state(true, false);
  EXPECT_EQ(memory_only, PersistenceState::kMemoryOnly);
  EXPECT_TRUE(is_false_confirmation(memory_only));

  const auto not_applied = persistence_state(false, true);
  EXPECT_EQ(not_applied, PersistenceState::kNotApplied);
  EXPECT_FALSE(is_false_confirmation(not_applied));
}

TEST(PersistenceIntegrityTest, InstanceFileWriteIsPersistedWithoutGlobalIndex) {
  const std::filesystem::path base =
      gda_test::test_temp_root() / "gda_instance_persistence_test";
  std::error_code ec;
  std::filesystem::remove_all(base, ec);
  std::filesystem::create_directories(base, ec);
#ifdef _WIN32
  _putenv_s("GODOT_AUTOPILOT_HOME", base.u8string().c_str());
#else
  setenv("GODOT_AUTOPILOT_HOME", base.u8string().c_str(), 1);
#endif

  godot_autopilot::InstanceRecord record;
  record.instance_id = "persisted-instance";
  record.pid = 4242;
  record.project_path = "C:/projects/Demo";
  record.endpoints.ipc.present = true;
  record.endpoints.ipc.kind = "unix";
  record.endpoints.ipc.path = "C:/gda/run/persisted.sock";
  record.gda_home = "C:/gda/home/.godot-autopilot";
  record.started_at = 1700000000;
  record.version = "0.1.0";
  ASSERT_TRUE(godot_autopilot::InstanceRegistry::write(record));

  const std::filesystem::path root = base / ".godot-autopilot";
  const bool written = !godot_autopilot::ProjectStore::instance_file_paths().empty();
  EXPECT_EQ(persistence_state(true, written), PersistenceState::kPersisted);
  EXPECT_FALSE(std::filesystem::exists(root / "instances.json"));

#ifdef _WIN32
  _putenv_s("GODOT_AUTOPILOT_HOME", "");
#else
  unsetenv("GODOT_AUTOPILOT_HOME");
#endif
  std::filesystem::remove_all(base, ec);
}
