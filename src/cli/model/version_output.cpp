#include "model/version_output.hpp"

#include <string>
#include <string_view>
#include <utility>

#include "model/envelope.hpp"
#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace model {

std::string version_envelope_line(std::string_view version) {
  JsonValue data = JsonValue::object();
  data.set("version", JsonValue::string(std::string(version)));
  const EnvelopeMeta meta;
  const JsonValue envelope = success_envelope("--version", std::move(data), meta, JsonValue::array());
  return render_json(envelope, false) + "\n";
}

}  // namespace model
}  // namespace cli
}  // namespace gda
