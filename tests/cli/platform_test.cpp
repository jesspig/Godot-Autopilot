#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "platform/platform.hpp"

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

std::string temp_name(const char* prefix) {
  return std::string(prefix) + std::to_string(clock_now_millis());
}

}  // namespace

TEST(PlatformClock, FormatsEpochAndLeapDay) {
  EXPECT_EQ(clock_format_iso_millis(0), "1970-01-01T00:00:00.000Z");
  EXPECT_EQ(clock_format_iso_millis(1709164800123LL), "2024-02-29T00:00:00.123Z");
  EXPECT_EQ(clock_format_iso_millis(-1), "1969-12-31T23:59:59.999Z");
}

TEST(PlatformClock, ParsesRoundTrip) {
  const std::int64_t values[] = {0, 1709164800123LL, 1893456000000LL, -86400001LL};
  for (const std::int64_t value : values) {
    const std::string text = clock_format_iso_millis(value);
    std::int64_t parsed = 0;
    ASSERT_TRUE(clock_parse_iso_millis(text, parsed)) << text;
    EXPECT_EQ(parsed, value) << text;
  }
}

TEST(PlatformClock, RejectsMalformedInput) {
  std::int64_t parsed = 0;
  EXPECT_FALSE(clock_parse_iso_millis("", parsed));
  EXPECT_FALSE(clock_parse_iso_millis("2024-13-01T00:00:00.000Z", parsed));
  EXPECT_FALSE(clock_parse_iso_millis("2024-02-29", parsed));
  EXPECT_FALSE(clock_parse_iso_millis("2024-02-29T00:00:00.000Z extra", parsed));
}

TEST(PlatformPath, JoinAndNormalize) {
  const std::string separator(1, path_separator());
  EXPECT_EQ(path_join("a", "b"), "a" + separator + "b");
  EXPECT_EQ(path_join("a" + separator, "b"), "a" + separator + "b");
  EXPECT_EQ(path_join("", "b"), "b");
  EXPECT_EQ(path_join("a", ""), "a");
  EXPECT_EQ(path_normalize("a" + separator + "." + separator + "b"), "a" + separator + "b");
  EXPECT_EQ(path_filename(path_join("a", "b.txt")), "b.txt");
  EXPECT_EQ(path_extension(path_join("a", "b.txt")), ".txt");
  EXPECT_EQ(path_extension(path_join("a", "b")), "");
  EXPECT_FALSE(path_is_absolute("a"));
}

TEST(PlatformPath, KeyIsCaseFoldedOnWindowsOnly) {
  const std::string upper = path_normalize("A" + std::string(1, path_separator()) + "B");
  const std::string key = path_key("A" + std::string(1, path_separator()) + "B");
  if (path_separator() == '\\') {
    EXPECT_EQ(key, "a\\b");
  } else {
    EXPECT_EQ(key, upper);
  }
}

TEST(PlatformEnv, RoundTripsAndDistinguishesEmpty) {
  ASSERT_TRUE(env_set("GDA_CLI_PLATFORM_TEST", "value"));
  std::string value;
  EXPECT_TRUE(env_get("GDA_CLI_PLATFORM_TEST", value));
  EXPECT_EQ(value, "value");
  EXPECT_TRUE(env_get_non_empty("GDA_CLI_PLATFORM_TEST", value));
  ASSERT_TRUE(env_set("GDA_CLI_PLATFORM_TEST", ""));
  EXPECT_TRUE(env_get("GDA_CLI_PLATFORM_TEST", value));
  EXPECT_TRUE(value.empty());
  EXPECT_FALSE(env_get_non_empty("GDA_CLI_PLATFORM_TEST", value));
  EXPECT_FALSE(env_get("GDA_CLI_PLATFORM_NO_SUCH_NAME", value));
}

TEST(PlatformFs, HandlesUnicodePathsAndBinaryBytes) {
  const std::string base = path_join(temp_root(), temp_name("gda-cli-platform-"));
  std::string error;
  ASSERT_TRUE(fs_make_directories(base, error)) << error;
  const std::string directory = path_join(base, "中文 目录");
  ASSERT_TRUE(fs_make_directories(directory, error)) << error;
  ASSERT_TRUE(fs_is_directory(directory));

  const std::string payload = std::string("line1\r\nline2\n\0tail", 19);
  const std::string file = path_join(directory, "结果 文件.bin");
  ASSERT_TRUE(fs_write_file(file, payload, error)) << error;
  EXPECT_TRUE(fs_exists(file));
  std::string read_back;
  ASSERT_TRUE(fs_read_file(file, read_back, error)) << error;
  EXPECT_EQ(read_back, payload);

  std::vector<std::string> entries;
  ASSERT_TRUE(fs_list_directory(directory, entries, error)) << error;
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0], "结果 文件.bin");

  const std::string renamed = path_join(directory, "renamed.bin");
  ASSERT_TRUE(fs_rename(file, renamed, error)) << error;
  EXPECT_FALSE(fs_exists(file));
  EXPECT_TRUE(fs_exists(renamed));

  ASSERT_TRUE(fs_remove_tree(base, error)) << error;
  EXPECT_FALSE(fs_exists(base));
}

TEST(PlatformFs, WritesDeepNestedPath) {
  std::string error;
  const std::string base = path_join(temp_root(), temp_name("gda-cli-deep-"));
  std::string deep = base;
  for (int index = 0; index < 8; ++index) deep = path_join(deep, "segment" + std::to_string(index));
  ASSERT_TRUE(fs_make_directories(deep, error)) << error;
  ASSERT_TRUE(fs_is_directory(deep));
  ASSERT_TRUE(fs_remove_tree(base, error)) << error;
}

TEST(PlatformInterrupt, ExposesExitCode130) { EXPECT_EQ(interrupt_exit_code(), 130); }

TEST(PlatformInterrupt, TracksAndClearsRequest) {
  clear_interrupted();
  EXPECT_FALSE(interrupted());
  request_interrupt();
  EXPECT_TRUE(interrupted());
  clear_interrupted();
  EXPECT_FALSE(interrupted());
}

TEST(PlatformInterrupt, InstallIsIdempotent) {
  install_interrupt_handler();
  install_interrupt_handler();
  clear_interrupted();
  EXPECT_FALSE(interrupted());
}

TEST(PlatformArguments, ReturnsTheProcessCommandLine) {
  const std::vector<std::string> args = command_line_arguments(0, nullptr);
  for (const std::string& token : args) {
    EXPECT_FALSE(token.empty());
    EXPECT_LT(token.size(), 4096u);
  }
}
