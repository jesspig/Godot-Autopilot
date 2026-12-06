#include <cstdio>
#include <string>
#include <string_view>

#include <version.hpp>

#include "model/version_output.hpp"
#include "platform/stdio.hpp"

namespace {

constexpr char kHelpPlaceholder[] =
    "gda-cpp is under construction; this build implements --version and --help only.\n";

int write_stdout(const std::string& text) {
  const std::size_t written = std::fwrite(text.data(), 1, text.size(), stdout);
  return written == text.size() ? 0 : 3;
}

int write_stderr(std::string_view text) {
  std::fwrite(text.data(), 1, text.size(), stderr);
  return 3;
}

}  // namespace

int main(int argc, char** argv) {
  gda::cli::platform::configure_binary_stdio();
  for (int index = 1; index < argc; ++index) {
    const std::string_view token(argv[index]);
    if (token == "--version") {
      return write_stdout(gda::cli::model::version_envelope_line(GDA_VERSION));
    }
  }
  for (int index = 1; index < argc; ++index) {
    const std::string_view token(argv[index]);
    if (token == "--help") {
      return write_stdout(std::string(kHelpPlaceholder));
    }
  }
  return write_stderr("[gda] gda-cpp is under construction; only --version and --help are implemented\n");
}
