#include "model/version_output.hpp"

#include <string>
#include <string_view>

#include "model/json_text.hpp"

namespace gda {
namespace cli {
namespace model {

std::string version_envelope_line(std::string_view version) {
  std::string out;
  out += "{\"schema_version\":1,\"ok\":true,\"command\":\"--version\",\"data\":{\"version\":";
  json::append_string(out, version);
  out += "},\"error\":null,\"meta\":{\"request_id\":\"\",\"instance_id\":\"\",\"project\":\"\",\"duration_ms\":0},\"warnings\":[]}\n";
  return out;
}

}  // namespace model
}  // namespace cli
}  // namespace gda
