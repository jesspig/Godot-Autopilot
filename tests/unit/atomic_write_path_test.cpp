#include "core/path_util.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using godot_autopilot::atomic_temp_path;
using godot_autopilot::write_file_atomically;

TEST(AtomicWritePathTest, TempPathIncludesSerialAndIsUnique) {
  const std::string a = atomic_temp_path("state.json", 11);
  const std::string b = atomic_temp_path("state.json", 12);
  EXPECT_NE(a, b);
  EXPECT_NE(a.find(".tmp-"), std::string::npos);
  EXPECT_NE(a.find("11"), std::string::npos);
}

TEST(AtomicWritePathTest, AutoSerialTempPathsDiffer) {
  EXPECT_NE(atomic_temp_path("state.json", 0), atomic_temp_path("state.json", 0));
}

TEST(AtomicWritePathTest, WriteReplacesContentWithoutTempResidue) {
  std::error_code ec;
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path(ec) / "gda_atomic_path_test";
  if (ec) return;
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);
  if (ec) return;
  const std::filesystem::path target = dir / "index.json";
  { std::ofstream(target, std::ios::binary) << "OLD"; }
  EXPECT_TRUE(write_file_atomically(target.string(), "NEW"));
  std::ifstream in(target, std::ios::binary);
  const std::string content((std::istreambuf_iterator<char>(in)), {});
  EXPECT_EQ(content, "NEW");
  for (const auto &entry : std::filesystem::directory_iterator(dir)) {
    EXPECT_EQ(entry.path().filename().string().find(".tmp-"), std::string::npos);
  }
  std::filesystem::remove_all(dir, ec);
}

TEST(AtomicWritePathTest, ConcurrentWritesLeaveValidFilesAndNoTempResidue) {
  std::error_code ec;
  const std::filesystem::path dir =
      std::filesystem::temp_directory_path(ec) / "gda_atomic_concurrent_test";
  if (ec) return;
  std::filesystem::remove_all(dir, ec);
  std::filesystem::create_directories(dir, ec);
  if (ec) return;

  constexpr int kWriters = 8;
  std::vector<bool> results(kWriters, false);
  std::vector<std::thread> writers;
  for (int index = 0; index < kWriters; ++index) {
    writers.emplace_back([dir, index, &results]() {
      const std::string name = "record-" + std::to_string(index) + ".json";
      results[static_cast<std::size_t>(index)] =
          write_file_atomically((dir / name).u8string(), std::string("{\"id\":") +
                                std::to_string(index) + "}");
    });
  }
  for (std::thread &writer : writers) writer.join();
  for (bool result : results) EXPECT_TRUE(result);

  int files = 0;
  for (const auto &entry : std::filesystem::directory_iterator(dir)) {
    EXPECT_EQ(entry.path().extension().string(), ".json");
    ++files;
  }
  EXPECT_EQ(files, kWriters);
  std::filesystem::remove_all(dir, ec);
}
