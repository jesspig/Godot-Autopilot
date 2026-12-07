#include "services/archive/crc32.hpp"

#include <cstddef>
#include <cstdint>

namespace gda {
namespace cli {
namespace services {
namespace archive {
namespace {

struct Crc32Table {
  std::uint32_t entries[256];
  Crc32Table() {
    for (std::uint32_t index = 0; index < 256; ++index) {
      std::uint32_t value = index;
      for (int bit = 0; bit < 8; ++bit) {
        value = (value & 1u) != 0 ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
      }
      entries[index] = value;
    }
  }
};

const Crc32Table& table() {
  static const Crc32Table instance;
  return instance;
}

}  // namespace

std::uint32_t crc32(std::string_view bytes) {
  std::uint32_t value = 0xFFFFFFFFu;
  for (const char ch : bytes) {
    value = table().entries[(value ^ static_cast<unsigned char>(ch)) & 0xFFu] ^ (value >> 8);
  }
  return value ^ 0xFFFFFFFFu;
}

}  // namespace archive
}  // namespace services
}  // namespace cli
}  // namespace gda
