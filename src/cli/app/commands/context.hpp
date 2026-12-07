#pragma once

#include <string>

#include "services/target/target.hpp"
#include "spec/parse_options.hpp"

namespace gda {
namespace cli {
namespace app {

namespace target = gda::cli::services::target;

struct CommandContext {
  const spec::OptionsView* options = nullptr;
  std::string cwd;
  std::string plugin_root;
  std::string cli_home;
  bool pretty = false;
  target::TargetContext targets;
};

}  // namespace app
}  // namespace cli
}  // namespace gda
