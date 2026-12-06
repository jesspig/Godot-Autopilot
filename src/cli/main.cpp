#include <string>
#include <string_view>
#include <vector>

#include <version.hpp>

#include "model/version_output.hpp"
#include "platform/platform.hpp"
#include "platform/stdio.hpp"

namespace {

constexpr char kHelpPlaceholder[] =
    "gda-cpp is under construction; this build implements --version and --help only.\n";

constexpr char kUnsupportedMessage[] =
    "[gda] gda-cpp is under construction; only --version and --help are implemented\n";

int emit(std::string_view text) {
  if (gda::cli::platform::interrupted()) return gda::cli::platform::interrupt_exit_code();
  return gda::cli::platform::write_stdout(text) ? 0 : 3;
}

}  // namespace

int main(int argc, char** argv) {
  gda::cli::platform::configure_binary_stdio();
  gda::cli::platform::install_interrupt_handler();
  const std::vector<std::string> args = gda::cli::platform::command_line_arguments(argc, argv);
  for (const std::string& token : args) {
    if (token == "--version") {
      return emit(gda::cli::model::version_envelope_line(GDA_VERSION));
    }
  }
  for (const std::string& token : args) {
    if (token == "--help") {
      return emit(kHelpPlaceholder);
    }
  }
  if (gda::cli::platform::interrupted()) return gda::cli::platform::interrupt_exit_code();
  gda::cli::platform::write_stderr(kUnsupportedMessage);
  return 3;
}
