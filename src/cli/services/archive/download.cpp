#include "services/archive/download.hpp"

#include <string>
#include <vector>

#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/crypto/sha256.hpp"

namespace gda {
namespace cli {
namespace services {
namespace archive {
namespace {

std::string curl_executable() {
  if (gda::cli::platform::path_separator() == '\\') {
    std::string root;
    if (gda::cli::platform::env_get_non_empty("SystemRoot", root)) {
      const std::string candidate =
          gda::cli::platform::path_join(gda::cli::platform::path_join(root, "System32"), "curl.exe");
      if (gda::cli::platform::fs_exists(candidate)) return candidate;
    }
    return "curl.exe";
  }
  return "curl";
}

DownloadResult attempt(const std::string& url, const std::string& target_path, int connect_timeout_sec,
                       int max_time_sec) {
  DownloadResult result;
  result.attempts = 1;
  gda::cli::platform::ProcessLaunch launch;
  launch.executable = curl_executable();
  launch.arguments = {"-fsSL", "--connect-timeout", std::to_string(connect_timeout_sec), "--max-time",
                      std::to_string(max_time_sec), "-o", target_path, url};
  const gda::cli::platform::ProcessStart started = gda::cli::platform::process_launch(launch);
  if (!started.started) {
    result.error = started.error;
    return result;
  }
  int exit_code = -1;
  if (!gda::cli::platform::process_wait_for(started.pid, (max_time_sec + 5) * 1000, exit_code)) {
    gda::cli::platform::process_terminate(started.pid, false);
    result.error = "curl timed out";
    return result;
  }
  if (exit_code != 0) {
    result.error = "curl exited with code " + std::to_string(exit_code);
    return result;
  }
  if (!gda::cli::platform::fs_exists(target_path)) {
    result.error = "curl produced no output file";
    return result;
  }
  result.ok = true;
  return result;
}

std::string lower_hex(std::string text) {
  for (char& ch : text) {
    if (ch >= 'A' && ch <= 'F') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return text;
}

bool looks_like_sha256(std::string_view text) {
  if (text.size() != 64) return false;
  for (const char ch : text) {
    const bool hex = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
    if (!hex) return false;
  }
  return true;
}

}  // namespace

DownloadResult download_url(const std::string& url, const std::string& target_path, int connect_timeout_sec,
                            int max_time_sec) {
  DownloadResult first = attempt(url, target_path, connect_timeout_sec, max_time_sec);
  if (first.ok) return first;
  DownloadResult second = attempt(url, target_path, connect_timeout_sec, max_time_sec);
  second.attempts = first.attempts + second.attempts;
  if (second.ok) return second;
  second.error = first.error + "; retry: " + second.error;
  return second;
}

bool verify_file_sha256(const std::string& path, std::string_view expected_hex, std::string& error) {
  error.clear();
  std::string bytes;
  if (!gda::cli::platform::fs_read_file(path, bytes, error)) return false;
  const std::string actual = gda::cli::services::crypto::sha256_hex(bytes);
  if (lower_hex(std::string(expected_hex)) != actual) {
    error = "sha256 mismatch for " + path + ": expected " + std::string(expected_hex) + ", got " + actual;
    return false;
  }
  return true;
}

bool parse_sha256sums(std::string_view text, std::string_view file_name, std::string& hex) {
  hex.clear();
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t end = text.find('\n', start);
    std::string line = end == std::string_view::npos ? std::string(text.substr(start))
                                                     : std::string(text.substr(start, end - start));
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty()) {
      std::size_t cursor = 0;
      while (cursor < line.size() && (line[cursor] == ' ' || line[cursor] == '\t')) ++cursor;
      const std::size_t digest_start = cursor;
      while (cursor < line.size() && line[cursor] != ' ' && line[cursor] != '\t') ++cursor;
      const std::string digest = line.substr(digest_start, cursor - digest_start);
      while (cursor < line.size() && (line[cursor] == ' ' || line[cursor] == '\t')) ++cursor;
      std::string name = line.substr(cursor);
      if (!name.empty() && name[0] == '*') name = name.substr(1);
      if (looks_like_sha256(digest) && (name == file_name || gda::cli::platform::path_filename(name) == file_name)) {
        hex = lower_hex(digest);
        return true;
      }
    }
    if (end == std::string_view::npos) break;
    start = end + 1;
  }
  return false;
}

}  // namespace archive
}  // namespace services
}  // namespace cli
}  // namespace gda
