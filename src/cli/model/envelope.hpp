#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "model/exit_codes.hpp"
#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace model {

struct EnvelopeMeta {
  std::string request_id;
  std::string instance_id;
  std::string project;
  double duration_ms = 0.0;
  std::vector<std::pair<std::string, JsonValue>> extra;
};

JsonValue success_envelope(std::string_view command, JsonValue data, const EnvelopeMeta& meta,
                           JsonValue warnings);
JsonValue failure_envelope(std::string_view command, ExitCode code, std::string_view message,
                           bool request_sent, std::string_view suggestion, const JsonValue* details,
                           const EnvelopeMeta& meta);
bool is_envelope_like(const JsonValue& value);
JsonValue normalize_envelope(const JsonValue& payload, std::string_view command,
                             const EnvelopeMeta& meta, bool ok);
std::string render_json(const JsonValue& value, bool pretty);
std::string hardcoded_failure_envelope();

}  // namespace model
}  // namespace cli
}  // namespace gda
