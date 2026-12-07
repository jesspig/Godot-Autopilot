#pragma once

#include <cstdint>
#include <string_view>

namespace gda {
namespace cli {
namespace services {
namespace archive {

std::uint32_t crc32(std::string_view bytes);

}  // namespace archive
}  // namespace services
}  // namespace cli
}  // namespace gda
