#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace gda {
namespace cli {
namespace services {
namespace target {

std::string normalized_path_key(std::string_view value);
bool matches_process_identity(std::int64_t record_pid, std::string_view record_started, std::int64_t observed_pid,
                              std::string_view observed_started);

}  // namespace target
}  // namespace services
}  // namespace cli
}  // namespace gda
