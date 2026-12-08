#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace gda {
namespace cli {
namespace services {
namespace crypto {

class Sha256 {
 public:
  Sha256();
  void update(std::string_view bytes);
  std::string hex_digest();

 private:
  void transform(const std::uint8_t* block);
  std::uint32_t state_[8];
  std::uint64_t total_bytes_ = 0;
  std::uint8_t buffer_[64];
  std::size_t buffered_ = 0;
  bool finished_ = false;
};

std::string sha256_hex(std::string_view bytes);

}  // namespace crypto
}  // namespace services
}  // namespace cli
}  // namespace gda
