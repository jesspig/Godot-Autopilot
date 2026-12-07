#pragma once

#include <string>
#include <string_view>

namespace gda {
namespace cli {
namespace services {
namespace archive {

constexpr std::size_t kInflateMaxOutputBytes = 256u * 1024u * 1024u;

bool inflate_raw(std::string_view input, std::string& out, std::string& error);

}  // namespace archive
}  // namespace services
}  // namespace cli
}  // namespace gda
