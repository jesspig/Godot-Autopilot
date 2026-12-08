#pragma once

#include <string>
#include <string_view>

namespace gda {
namespace cli {
namespace services {
namespace archive {

struct DownloadResult {
  bool ok = false;
  int attempts = 0;
  std::string error;
};

DownloadResult download_url(const std::string& url, const std::string& target_path, int connect_timeout_sec,
                            int max_time_sec);
bool verify_file_sha256(const std::string& path, std::string_view expected_hex, std::string& error);
bool parse_sha256sums(std::string_view text, std::string_view file_name, std::string& hex);

}  // namespace archive
}  // namespace services
}  // namespace cli
}  // namespace gda
