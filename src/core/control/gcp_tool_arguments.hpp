#ifndef GODOT_AUTOPILOT_GCP_TOOL_ARGUMENTS_HPP
#define GODOT_AUTOPILOT_GCP_TOOL_ARGUMENTS_HPP

#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

#include "core/protocol/gcp_envelope.hpp"
#include "tools/base/tool_registry.hpp"
#include "tools/base/tool_spec.hpp"
#include "util/input_guards.hpp"
#include "util/json_value.hpp"

namespace godot_autopilot {
namespace control {

using JsonValue = godot_autopilot::util::JsonValue;

struct GcpArgumentBuildResult {
  JsonValue arguments{JsonValue::object_tag};
  bool ok = true;
  std::string error;
};

inline bool gcp_reserved_param_key(const std::string &key) {
  return key == "tool" || key == "generation" || key == "wait" ||
         key == "deferred" || key == "await_async" || key == "_meta";
}
inline std::map<std::string, std::string>
gcp_declared_param_types(const ToolRegistry *registry, const std::string &tool) {
  std::map<std::string, std::string> types;
  if (registry == nullptr) {
    return types;
  }
  const std::shared_ptr<ToolBase> target = registry->find_any(tool);
  if (target == nullptr) {
    return types;
  }
  const auto *spec_tool = dynamic_cast<const SpecTool *>(target.get());
  if (spec_tool == nullptr) {
    return types;
  }
  for (const ParamSpec &param : spec_tool->spec().params) {
    types[param.name] = param.type;
  }
  return types;
}

inline bool gcp_strict_double(const std::string &text, double &out) {
  if (text.empty()) {
    return false;
  }
  const char *first = text.data();
  const char *last = first + text.size();
  double parsed = 0.0;
  const std::from_chars_result result =
      std::from_chars(first, last, parsed, std::chars_format::general);
  if (result.ec != std::errc{} || result.ptr != last || !std::isfinite(parsed)) {
    return false;
  }
  out = parsed;
  return true;
}

inline GcpArgumentBuildResult gcp_invalid_argument(const std::string &parameter,
                                                   const std::string &type) {
  GcpArgumentBuildResult result;
  result.ok = false;
  JsonValue body(JsonValue::object_tag);
  body["error"] = JsonValue("invalid " + type + " parameter: " + parameter);
  body["code"] = JsonValue("invalid_argument");
  body["parameter"] = JsonValue(parameter);
  body["expected_type"] = JsonValue(type);
  result.error = body.Dump();
  return result;
}

inline GcpArgumentBuildResult
build_gcp_tool_arguments(const gda::gcp::Params &params,
                         const std::map<std::string, std::string> &types) {
  GcpArgumentBuildResult result;
  for (const gda::gcp::Param &param : params) {
    if (gcp_reserved_param_key(param.key)) {
      continue;
    }
    if (param.key == "confirm") {
      result.arguments[param.key] = JsonValue(
          param.value == "true" || param.value == "1" || param.value == "yes");
      continue;
    }
    if (!param.typed_value.empty()) {
      try {
        result.arguments[param.key] =
            JsonValue::Parse(param.typed_value, util::DuplicateKeyPolicy::strict);
      } catch (...) {
        return gcp_invalid_argument(param.key, "json");
      }
      continue;
    }
    const std::map<std::string, std::string>::const_iterator found =
        types.find(param.key);
    if (found == types.end()) {
      result.arguments[param.key] = JsonValue(param.value);
      continue;
    }
    const std::string &type = found->second;
    if (type == "integer") {
      int64_t parsed = 0;
      if (!util::parse_signed_decimal_int64(param.value, parsed)) {
        return gcp_invalid_argument(param.key, type);
      }
      result.arguments[param.key] = JsonValue(parsed);
    } else if (type == "number") {
      double parsed = 0.0;
      if (!gcp_strict_double(param.value, parsed)) {
        return gcp_invalid_argument(param.key, type);
      }
      int64_t integral = 0;
      if (param.value.find_first_of(".eE") == std::string::npos &&
          util::parse_signed_decimal_int64(param.value, integral)) {
        result.arguments[param.key] = JsonValue(integral);
      } else {
        result.arguments[param.key] = JsonValue(parsed);
      }
    } else if (type == "boolean") {
      if (param.value == "true") {
        result.arguments[param.key] = JsonValue(true);
      } else if (param.value == "false") {
        result.arguments[param.key] = JsonValue(false);
      } else {
        return gcp_invalid_argument(param.key, type);
      }
    } else if (type == "object" || type == "array") {
      JsonValue parsed;
      try {
        parsed = JsonValue::Parse(param.value, util::DuplicateKeyPolicy::strict);
      } catch (...) {
        return gcp_invalid_argument(param.key, type);
      }
      const bool shape_ok = type == "object" ? parsed.IsObject() : parsed.IsArray();
      if (!shape_ok) {
        return gcp_invalid_argument(param.key, type);
      }
      result.arguments[param.key] = std::move(parsed);
    } else {
      result.arguments[param.key] = JsonValue(param.value);
    }
  }
  return result;
}

} // namespace control
} // namespace godot_autopilot

#endif
