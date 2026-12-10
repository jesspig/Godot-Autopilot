#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/archive/crc32.hpp"
#include "services/archive/download.hpp"
#include "services/archive/inflate.hpp"
#include "services/archive/zip.hpp"
#include "services/crypto/sha256.hpp"

namespace {

using namespace gda::cli::services::archive;

std::string temp_root() {
  std::string configured;
  if (gda::cli::platform::env_get_non_empty("GDA_TEST_TMPDIR", configured)) return configured;
  std::string current;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(current, error)) return std::string(".");
  return gda::cli::platform::path_join(current, "gda_test_tmp");
}

void put_u16(std::string& out, std::uint16_t value) {
  out.push_back(static_cast<char>(value & 0xFFu));
  out.push_back(static_cast<char>((value >> 8) & 0xFFu));
}

void put_u32(std::string& out, std::uint32_t value) {
  for (int shift = 0; shift < 32; shift += 8) out.push_back(static_cast<char>((value >> shift) & 0xFFu));
}

struct ZipFixtureEntry {
  std::string name;
  std::string content;
  std::uint16_t method = 0;
  bool symlink = false;
};

std::string build_zip(const std::vector<ZipFixtureEntry>& entries) {
  std::string out;
  struct Offset {
    std::uint32_t local = 0;
    std::uint32_t crc = 0;
    std::uint32_t size = 0;
    std::string name;
    std::uint16_t method = 0;
    bool symlink = false;
  };
  std::vector<Offset> offsets;
  for (const ZipFixtureEntry& entry : entries) {
    Offset offset;
    offset.local = static_cast<std::uint32_t>(out.size());
    offset.crc = crc32(entry.content);
    offset.size = static_cast<std::uint32_t>(entry.content.size());
    offset.name = entry.name;
    offset.method = entry.method;
    offset.symlink = entry.symlink;
    put_u32(out, 0x04034b50u);
    put_u16(out, 20);
    put_u16(out, 0);
    put_u16(out, entry.method);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u32(out, offset.crc);
    put_u32(out, offset.size);
    put_u32(out, offset.size);
    put_u16(out, static_cast<std::uint16_t>(entry.name.size()));
    put_u16(out, 0);
    out += entry.name;
    out += entry.content;
    offsets.push_back(offset);
  }
  const std::uint32_t directory_start = static_cast<std::uint32_t>(out.size());
  for (const Offset& offset : offsets) {
    put_u32(out, 0x02014b50u);
    put_u16(out, 0x0314);
    put_u16(out, 20);
    put_u16(out, 0);
    put_u16(out, offset.method);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u32(out, offset.crc);
    put_u32(out, offset.size);
    put_u32(out, offset.size);
    put_u16(out, static_cast<std::uint16_t>(offset.name.size()));
    put_u16(out, 0);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u16(out, 0);
    put_u32(out, offset.symlink ? 0xA1FF0000u : 0x81A40000u);
    put_u32(out, offset.local);
    out += offset.name;
  }
  const std::uint32_t directory_size = static_cast<std::uint32_t>(out.size()) - directory_start;
  put_u32(out, 0x06054b50u);
  put_u16(out, 0);
  put_u16(out, 0);
  put_u16(out, static_cast<std::uint16_t>(offsets.size()));
  put_u16(out, static_cast<std::uint16_t>(offsets.size()));
  put_u32(out, directory_size);
  put_u32(out, directory_start);
  put_u16(out, 0);
  return out;
}

class ArchiveTest : public ::testing::Test {
 protected:
  void SetUp() override {
    root_ = gda::cli::platform::path_join(
        temp_root(), "gda-archive-" + std::to_string(gda::cli::platform::process_current_pid()) + "-" +
                         std::to_string(gda::cli::platform::clock_now_millis()));
    std::string error;
    ASSERT_TRUE(gda::cli::platform::fs_make_directories(root_, error)) << error;
  }

  void TearDown() override {
    std::string error;
    gda::cli::platform::fs_remove_tree(root_, error);
  }

  std::string root_;
};

}  // namespace

TEST(ArchiveChecksums, Crc32MatchesTheKnownVector) {
  EXPECT_EQ(crc32("123456789"), 0xCBF43926u);
  EXPECT_EQ(crc32(""), 0u);
}

TEST(ArchiveInflate, DecodesStoredBlocks) {
  const std::string bytes =
      std::string("\x01\x05\x00\xFA\xFF", 5) + std::string("hello", 5);
  std::string out;
  std::string error;
  ASSERT_TRUE(inflate_raw(bytes, out, error)) << error;
  EXPECT_EQ(out, "hello");
}

TEST(ArchiveInflate, DecodesRealDeflateStreams) {
  const char* hex = "CB48CDC9C957C84022CBF38B7252A0EC94D4B49CC4925400";
  std::string bytes;
  for (int index = 0; hex[index] != '\0' && hex[index + 1] != '\0'; index += 2) {
    const auto digit = [](char ch) -> int {
      if (ch >= '0' && ch <= '9') return ch - '0';
      if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
      return ch - 'a' + 10;
    };
    bytes.push_back(static_cast<char>((digit(hex[index]) << 4) | digit(hex[index + 1])));
  }
  std::string out;
  std::string error;
  ASSERT_TRUE(inflate_raw(bytes, out, error)) << error;
  EXPECT_EQ(out, "hello hello hello world hello deflate");
}

TEST(ArchiveInflate, RejectsTruncatedStreams) {
  std::string out;
  std::string error;
  EXPECT_FALSE(inflate_raw(std::string("\xFF", 1), out, error));
  EXPECT_FALSE(error.empty());
}

TEST_F(ArchiveTest, ExtractsStoredZipEntries) {
  std::vector<ZipFixtureEntry> entries;
  ZipFixtureEntry first;
  first.name = "a.txt";
  first.content = "alpha";
  entries.push_back(first);
  ZipFixtureEntry second;
  second.name = "dir/b.txt";
  second.content = "beta";
  entries.push_back(second);
  const std::string zip = build_zip(entries);
  const std::string destination = gda::cli::platform::path_join(root_, "unpacked");
  std::string error;
  ASSERT_TRUE(extract_zip(zip, destination, error)) << error;
  std::string content;
  ASSERT_TRUE(gda::cli::platform::fs_read_file(gda::cli::platform::path_join(destination, "a.txt"), content, error))
      << error;
  EXPECT_EQ(content, "alpha");
  ASSERT_TRUE(gda::cli::platform::fs_read_file(
      gda::cli::platform::path_join(gda::cli::platform::path_join(destination, "dir"), "b.txt"), content, error))
      << error;
  EXPECT_EQ(content, "beta");
}

TEST_F(ArchiveTest, RejectsZipSlipEntries) {
  std::vector<ZipFixtureEntry> entries;
  ZipFixtureEntry malicious;
  malicious.name = "../evil.txt";
  malicious.content = "bad";
  entries.push_back(malicious);
  const std::string zip = build_zip(entries);
  const std::string destination = gda::cli::platform::path_join(root_, "unpacked");
  std::string error;
  EXPECT_FALSE(extract_zip(zip, destination, error));
  EXPECT_NE(error.find("escapes the destination"), std::string::npos) << error;
  EXPECT_FALSE(gda::cli::platform::fs_exists(gda::cli::platform::path_join(root_, "evil.txt")));
}

TEST_F(ArchiveTest, NormalizesLeadingSlashesAndDotSegments) {
  std::vector<ZipFixtureEntry> entries;
  ZipFixtureEntry first;
  first.name = "//safe.txt";
  first.content = "alpha";
  entries.push_back(first);
  ZipFixtureEntry second;
  second.name = "./dir/./b.txt";
  second.content = "beta";
  entries.push_back(second);
  const std::string zip = build_zip(entries);
  const std::string destination = gda::cli::platform::path_join(root_, "unpacked");
  std::string error;
  ASSERT_TRUE(extract_zip(zip, destination, error)) << error;
  std::string content;
  ASSERT_TRUE(gda::cli::platform::fs_read_file(
      gda::cli::platform::path_join(destination, "safe.txt"), content, error)) << error;
  EXPECT_EQ(content, "alpha");
  ASSERT_TRUE(gda::cli::platform::fs_read_file(
      gda::cli::platform::path_join(gda::cli::platform::path_join(destination, "dir"), "b.txt"),
      content, error)) << error;
  EXPECT_EQ(content, "beta");
}

TEST_F(ArchiveTest, RejectsNormalizedTraversalEntries) {
  std::vector<ZipFixtureEntry> entries;
  ZipFixtureEntry malicious;
  malicious.name = ".//../evil.txt";
  malicious.content = "bad";
  entries.push_back(malicious);
  const std::string zip = build_zip(entries);
  const std::string destination = gda::cli::platform::path_join(root_, "unpacked");
  std::string error;
  EXPECT_FALSE(extract_zip(zip, destination, error));
}

TEST_F(ArchiveTest, RejectsUnsupportedCompressionMethods) {
  std::vector<ZipFixtureEntry> entries;
  ZipFixtureEntry entry;
  entry.name = "a.txt";
  entry.content = "alpha";
  entry.method = 12;
  entries.push_back(entry);
  const std::string zip = build_zip(entries);
  const std::string destination = gda::cli::platform::path_join(root_, "unpacked");
  std::string error;
  EXPECT_FALSE(extract_zip(zip, destination, error));
  EXPECT_NE(error.find("unsupported zip compression method: 12"), std::string::npos) << error;
}

TEST_F(ArchiveTest, SkipsSymbolicLinks) {
  std::vector<ZipFixtureEntry> entries;
  ZipFixtureEntry link;
  link.name = "link";
  link.content = "target";
  link.symlink = true;
  entries.push_back(link);
  const std::string zip = build_zip(entries);
  const std::string destination = gda::cli::platform::path_join(root_, "unpacked");
  std::string error;
  ASSERT_TRUE(extract_zip(zip, destination, error)) << error;
  EXPECT_FALSE(gda::cli::platform::fs_exists(gda::cli::platform::path_join(destination, "link")));
}

TEST_F(ArchiveTest, StagedExtractionReplacesTheDestination) {
  const std::string destination = gda::cli::platform::path_join(root_, "plugin");
  std::string error;
  ASSERT_TRUE(gda::cli::platform::fs_make_directories(destination, error)) << error;
  ASSERT_TRUE(gda::cli::platform::fs_write_file(gda::cli::platform::path_join(destination, "stale.txt"), "old", error))
      << error;
  std::vector<ZipFixtureEntry> entries;
  ZipFixtureEntry entry;
  entry.name = "fresh.txt";
  entry.content = "new";
  entries.push_back(entry);
  ASSERT_TRUE(extract_zip_staged(build_zip(entries), destination, error)) << error;
  EXPECT_FALSE(gda::cli::platform::fs_exists(gda::cli::platform::path_join(destination, "stale.txt")));
  EXPECT_TRUE(gda::cli::platform::fs_exists(gda::cli::platform::path_join(destination, "fresh.txt")));
  EXPECT_FALSE(gda::cli::platform::fs_exists(destination + ".gda-staging-" +
                                             std::to_string(gda::cli::platform::process_current_pid())));
}

TEST_F(ArchiveTest, DownloadsThroughTheSystemCurl) {
  const std::string source = gda::cli::platform::path_join(root_, "source.bin");
  std::string error;
  ASSERT_TRUE(gda::cli::platform::fs_write_file(source, "downloaded-bytes", error)) << error;
  std::string url = "file:///";
  for (const char ch : source) url.push_back(ch == '\\' ? '/' : ch);
  const std::string target = gda::cli::platform::path_join(root_, "target.bin");
  const DownloadResult result = download_url(url, target, 5, 20);
  ASSERT_TRUE(result.ok) << result.error;
  std::string content;
  ASSERT_TRUE(gda::cli::platform::fs_read_file(target, content, error)) << error;
  EXPECT_EQ(content, "downloaded-bytes");
}

TEST_F(ArchiveTest, ReportsDownloadFailures) {
  const std::string target = gda::cli::platform::path_join(root_, "missing.bin");
  const DownloadResult result = download_url("file:///definitely/not/here.bin", target, 2, 5);
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.attempts, 2);
  EXPECT_FALSE(result.error.empty());
}

TEST_F(ArchiveTest, VerifiesSha256Sums) {
  const std::string file = gda::cli::platform::path_join(root_, "addons.zip");
  std::string error;
  ASSERT_TRUE(gda::cli::platform::fs_write_file(file, "payload", error)) << error;
  const std::string digest = gda::cli::services::crypto::sha256_hex("payload");
  const std::string sums = digest + "  addons.zip\n" +
                           gda::cli::services::crypto::sha256_hex("other") + "  other.zip\n";
  std::string parsed;
  ASSERT_TRUE(parse_sha256sums(sums, "addons.zip", parsed));
  EXPECT_EQ(parsed, digest);
  EXPECT_TRUE(verify_file_sha256(file, parsed, error)) << error;
  EXPECT_FALSE(verify_file_sha256(file, std::string(64, 'b'), error));
  EXPECT_FALSE(parse_sha256sums(sums, "missing.zip", parsed));
}
