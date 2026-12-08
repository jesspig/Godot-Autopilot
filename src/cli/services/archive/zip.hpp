#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gda {
namespace cli {
namespace services {
namespace archive {

struct ZipEntry {
  std::string name;
  bool is_directory = false;
  bool is_symlink = false;
  std::uint16_t method = 0;
  std::uint32_t crc = 0;
  std::uint64_t compressed_size = 0;
  std::uint64_t uncompressed_size = 0;
  std::uint64_t local_header_offset = 0;
};

bool is_safe_archive_entry(std::string_view entry);
bool read_zip_directory(std::string_view bytes, std::vector<ZipEntry>& out, std::string& error);
bool extract_zip(std::string_view bytes, const std::string& destination, std::string& error);
bool extract_zip_staged(std::string_view bytes, const std::string& destination, std::string& error);

}  // namespace archive
}  // namespace services
}  // namespace cli
}  // namespace gda
