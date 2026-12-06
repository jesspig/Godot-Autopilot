#include "platform/stdio.hpp"

#include <cstdio>

#include <fcntl.h>
#include <io.h>

namespace gda {
namespace cli {
namespace platform {

void configure_binary_stdio() {
  _setmode(_fileno(stdout), _O_BINARY);
  _setmode(_fileno(stderr), _O_BINARY);
}

}  // namespace platform
}  // namespace cli
}  // namespace gda
