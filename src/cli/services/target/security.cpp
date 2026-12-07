#include "services/target/security.hpp"

#include <cstddef>
#include <string>

#include "platform/platform.hpp"

namespace gda {
namespace cli {
namespace services {
namespace target {

std::string normalized_path_key(std::string_view value) {
  std::string text(value);
  for (char& ch : text) {
    if (ch == '\\') ch = '/';
  }
  while (text.size() > 1 && text.back() == '/') text.pop_back();
  return text;
}

bool matches_process_identity(std::int64_t record_pid, std::string_view record_started, std::int64_t observed_pid,
                              std::string_view observed_started) {
  if (record_pid <= 0 || observed_pid != record_pid) return false;
  if (!record_started.empty() && !observed_started.empty()) {
    const bool numeric = (record_started.find_first_not_of("-0123456789") == std::string_view::npos) &&
                         (observed_started.find_first_not_of("-0123456789") == std::string_view::npos);
    if (numeric) {
      if (std::stoll(std::string(record_started)) != std::stoll(std::string(observed_started))) return false;
    } else if (record_started != observed_started) {
      return false;
    }
  }
  return true;
}

}  // namespace target
}  // namespace services
}  // namespace cli
}  // namespace gda
