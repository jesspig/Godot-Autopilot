#include "platform/platform.hpp"

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__)
#include <sys/random.h>
#elif defined(__linux__)
#include <cerrno>
#include <sys/random.h>
#else
#include <unistd.h>
#endif

namespace gda {
namespace cli {
namespace platform {

bool crypto_random_bytes(void* buffer, std::size_t size) {
#ifdef _WIN32
  return BCRYPT_SUCCESS(BCryptGenRandom(nullptr, static_cast<PUCHAR>(buffer), static_cast<ULONG>(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
#elif defined(__APPLE__)
  return getentropy(buffer, size) == 0;
#elif defined(__linux__)
  unsigned char* cursor = static_cast<unsigned char*>(buffer);
  while (size > 0) {
    const ssize_t taken = ::getrandom(cursor, size, 0);
    if (taken < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    if (taken == 0) return false;
    cursor += taken;
    size -= static_cast<std::size_t>(taken);
  }
  return true;
#else
  unsigned char* cursor = static_cast<unsigned char*>(buffer);
  while (size > 0) {
    const std::size_t chunk = size > 256 ? 256 : size;
    if (::getentropy(cursor, chunk) != 0) return false;
    cursor += chunk;
    size -= chunk;
  }
  return true;
#endif
}

}  // namespace platform
}  // namespace cli
}  // namespace gda
