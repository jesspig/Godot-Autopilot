#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gda {
namespace cli {
namespace services {
namespace update {

struct ApplyFlags {
  std::string source;
  std::string target;
  std::string expected_version;
  std::string log_path;
  std::int64_t parent_pid = 0;
  bool skip_verify = false;
};

bool parse_apply_flags(const std::vector<std::string>& args, ApplyFlags& out, std::string& error);
int apply_update(const ApplyFlags& flags, const std::string& plugin_root,
                 const std::string& current_executable, std::int64_t parent_pid);
int cleanup_stale_update_artifacts(const std::string& target, std::vector<std::string>& removed);
int cleanup_stale_new_files(const std::string& target);
std::string update_result_path(const std::string& plugin_root);

}  // namespace update
}  // namespace services
}  // namespace cli
}  // namespace gda
