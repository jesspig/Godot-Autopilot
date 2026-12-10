#include "services/archive/zip.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/archive/crc32.hpp"
#include "services/archive/inflate.hpp"

namespace gda {
namespace cli {
namespace services {
namespace archive {
namespace {

std::uint16_t read_u16(std::string_view bytes, std::size_t offset) {
  if (offset + 2 > bytes.size()) return 0;
  return static_cast<std::uint16_t>(static_cast<unsigned char>(bytes[offset]) |
                                    (static_cast<std::uint16_t>(static_cast<unsigned char>(bytes[offset + 1])) << 8));
}

std::uint32_t read_u32(std::string_view bytes, std::size_t offset) {
  if (offset + 4 > bytes.size()) return 0;
  return static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset])) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset + 1])) << 8) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset + 2])) << 16) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset + 3])) << 24);
}

std::string entry_name(std::string_view bytes, std::size_t offset, std::size_t length) {
  if (offset + length > bytes.size()) return std::string();
  return std::string(bytes.substr(offset, length));
}

std::string normalize_name(std::string_view name) {
  std::string out(name);
  for (char& ch : out) {
    if (ch == '\\') ch = '/';
  }
  while (!out.empty() && out[0] == '/') out.erase(out.begin());
  std::size_t dot_slash = 0;
  while (out.compare(dot_slash, 2, "./") == 0) dot_slash += 2;
  if (dot_slash > 0) out.erase(0, dot_slash);
  return out;
}

}  // namespace

bool is_safe_archive_entry(std::string_view entry) {
  if (entry.empty()) return false;
  if (entry.find('\0') != std::string_view::npos) return false;
  const std::string normalized = normalize_name(entry);
  if (normalized[0] == '/') return false;
  if (normalized.size() >= 2 && normalized[1] == ':') return false;
  std::vector<std::string> segments;
  std::size_t start = 0;
  while (start <= normalized.size()) {
    const std::size_t end = normalized.find('/', start);
    const std::string segment =
        end == std::string::npos ? normalized.substr(start) : normalized.substr(start, end - start);
    if (!segment.empty()) segments.push_back(segment);
    if (end == std::string::npos) break;
    start = end + 1;
  }
  if (segments.empty()) return false;
  for (const std::string& segment : segments) {
    if (segment == "..") return false;
  }
  return true;
}

bool read_zip_directory(std::string_view bytes, std::vector<ZipEntry>& out, std::string& error) {
  out.clear();
  error.clear();
  if (bytes.size() < 22) {
    error = "zip archive is too small";
    return false;
  }
  const std::size_t search_start = bytes.size() > 65557 ? bytes.size() - 65557 : 0;
  std::int64_t eocd = -1;
  for (std::int64_t offset = static_cast<std::int64_t>(bytes.size()) - 22;
       offset >= static_cast<std::int64_t>(search_start); --offset) {
    if (read_u32(bytes, static_cast<std::size_t>(offset)) == 0x06054b50u) {
      eocd = offset;
      break;
    }
  }
  if (eocd < 0) {
    error = "zip archive has no end of central directory";
    return false;
  }
  const std::size_t directory_offset = static_cast<std::size_t>(eocd);
  const std::uint16_t entry_count = read_u16(bytes, directory_offset + 10);
  const std::uint32_t directory_size = read_u32(bytes, directory_offset + 12);
  const std::uint32_t directory_start = read_u32(bytes, directory_offset + 16);
  if (entry_count == 0xFFFFu || directory_size == 0xFFFFFFFFu || directory_start == 0xFFFFFFFFu) {
    error = "zip64 archives are not supported";
    return false;
  }
  std::size_t cursor = directory_start;
  for (std::uint16_t index = 0; index < entry_count; ++index) {
    if (read_u32(bytes, cursor) != 0x02014b50u) {
      error = "zip central directory is corrupt";
      return false;
    }
    ZipEntry entry;
    const std::uint16_t version_made_by = read_u16(bytes, cursor + 4);
    entry.method = read_u16(bytes, cursor + 10);
    entry.crc = read_u32(bytes, cursor + 16);
    entry.compressed_size = read_u32(bytes, cursor + 20);
    entry.uncompressed_size = read_u32(bytes, cursor + 24);
    const std::uint16_t name_length = read_u16(bytes, cursor + 28);
    const std::uint16_t extra_length = read_u16(bytes, cursor + 30);
    const std::uint16_t comment_length = read_u16(bytes, cursor + 32);
    const std::uint32_t external_attributes = read_u32(bytes, cursor + 38);
    entry.local_header_offset = read_u32(bytes, cursor + 42);
    entry.name = entry_name(bytes, cursor + 46, name_length);
    entry.is_directory = !entry.name.empty() && (entry.name.back() == '/' || entry.name.back() == '\\');
    const bool unix_attributes =
        version_made_by >> 8 == 3 || version_made_by >> 8 == 19 || version_made_by >> 8 == 20;
    if (unix_attributes && ((external_attributes >> 16) & 0xF000u) == 0xA000u) entry.is_symlink = true;
    if (entry.compressed_size == 0xFFFFFFFFu || entry.uncompressed_size == 0xFFFFFFFFu ||
        entry.local_header_offset == 0xFFFFFFFFu) {
      error = "zip64 entries are not supported";
      return false;
    }
    out.push_back(entry);
    cursor += 46u + name_length + extra_length + comment_length;
  }
  return true;
}

bool extract_zip(std::string_view bytes, const std::string& destination, std::string& error) {
  error.clear();
  std::vector<ZipEntry> entries;
  if (!read_zip_directory(bytes, entries, error)) return false;
  if (!gda::cli::platform::fs_make_directories(destination, error)) return false;
  for (const ZipEntry& entry : entries) {
    if (!is_safe_archive_entry(entry.name)) {
      error = "zip entry escapes the destination: " + entry.name;
      return false;
    }
    const std::string relative = normalize_name(entry.name);
    if (!is_safe_archive_entry(relative)) {
      error = "zip entry escapes the destination: " + entry.name;
      return false;
    }
    const std::string target = gda::cli::platform::path_join(destination, relative);
    if (entry.is_directory) {
      if (!gda::cli::platform::fs_make_directories(target, error)) return false;
      continue;
    }
    if (entry.is_symlink) continue;
    if (entry.method != 0 && entry.method != 8) {
      error = "unsupported zip compression method: " + std::to_string(entry.method);
      return false;
    }
    const std::size_t local = static_cast<std::size_t>(entry.local_header_offset);
    if (read_u32(bytes, local) != 0x04034b50u) {
      error = "zip local header is corrupt: " + entry.name;
      return false;
    }
    const std::uint16_t local_name_length = read_u16(bytes, local + 26);
    const std::uint16_t local_extra_length = read_u16(bytes, local + 28);
    const std::size_t data_offset = local + 30u + local_name_length + local_extra_length;
    if (data_offset + entry.compressed_size > bytes.size()) {
      error = "zip entry payload is truncated: " + entry.name;
      return false;
    }
    const std::string_view payload = bytes.substr(data_offset, entry.compressed_size);
    std::string content;
    if (entry.method == 0) {
      content = std::string(payload);
    } else if (!inflate_raw(payload, content, error)) {
      error = "zip entry could not be inflated: " + entry.name + ": " + error;
      return false;
    }
    if (content.size() != entry.uncompressed_size) {
      error = "zip entry size mismatch: " + entry.name;
      return false;
    }
    if (crc32(content) != entry.crc) {
      error = "zip entry crc mismatch: " + entry.name;
      return false;
    }
    const std::string directory = gda::cli::platform::path_parent(target);
    if (!gda::cli::platform::fs_make_directories(directory, error)) return false;
    const std::string temp = target + "." + std::to_string(gda::cli::platform::process_current_pid()) + ".tmp";
    if (!gda::cli::platform::fs_write_file(temp, content, error)) return false;
    if (!gda::cli::platform::fs_replace_file(temp, target, error)) return false;
  }
  return true;
}

bool extract_zip_staged(std::string_view bytes, const std::string& destination, std::string& error) {
  error.clear();
  const std::string staging =
      destination + ".gda-staging-" + std::to_string(gda::cli::platform::process_current_pid());
  std::string cleanup_error;
  gda::cli::platform::fs_remove_tree(staging, cleanup_error);
  if (!extract_zip(bytes, staging, error)) {
    std::string ignored;
    gda::cli::platform::fs_remove_tree(staging, ignored);
    return false;
  }
  const std::string backup =
      destination + ".gda-backup-" + std::to_string(gda::cli::platform::process_current_pid());
  const bool had_destination = gda::cli::platform::fs_exists(destination);
  if (had_destination) {
    gda::cli::platform::fs_remove_tree(backup, cleanup_error);
    if (!gda::cli::platform::fs_rename(destination, backup, error)) {
      std::string ignored;
      gda::cli::platform::fs_remove_tree(staging, ignored);
      return false;
    }
  }
  if (!gda::cli::platform::fs_rename(staging, destination, error)) {
    if (had_destination) {
      std::string restore_error;
      gda::cli::platform::fs_rename(backup, destination, restore_error);
    }
    std::string ignored;
    gda::cli::platform::fs_remove_tree(staging, ignored);
    return false;
  }
  if (had_destination) {
    std::string ignored;
    gda::cli::platform::fs_remove_tree(backup, ignored);
  }
  return true;
}

}  // namespace archive
}  // namespace services
}  // namespace cli
}  // namespace gda
