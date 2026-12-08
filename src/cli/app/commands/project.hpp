#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "app/commands/context.hpp"

namespace gda {
namespace cli {
namespace app {

struct ProjectSummary {
  std::string name;
  std::string path;
  std::string hash;
  std::int64_t instances = 0;
  std::string last_active;
  bool live = false;
};

void project_list_summaries(const std::string& plugin_root, std::vector<ProjectSummary>& out);
int project_list(const CommandContext& context);
int project_info(const CommandContext& context, const std::string& key);

}  // namespace app
}  // namespace cli
}  // namespace gda
