#ifndef GODOT_AUTOPILOT_TOOL_ARGS_HPP
#define GODOT_AUTOPILOT_TOOL_ARGS_HPP

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "util/json_value.hpp"
#include "util/tool_outcome.hpp"
#include <tools/base/schema_builder.hpp>

namespace godot_autopilot {

class ToolArgError : public std::runtime_error {
public:
  explicit ToolArgError(const std::string &message,
                        godot_autopilot::util::ErrorCode code =
                            godot_autopilot::util::ErrorCode::internal_error)
      : std::runtime_error(message), message_(message), code_(code) {}

  const char *what() const noexcept override { return message_.c_str(); }

  godot_autopilot::util::ErrorCode code() const noexcept { return code_; }

 private:
  std::string message_;
  godot_autopilot::util::ErrorCode code_;
};

class Args {
public:
  Args(const godot_autopilot::util::JsonValue &raw, const std::vector<schema::ParamDef> &params);

  bool has(const std::string &name) const;
  bool is_null(const std::string &name) const;
  std::optional<std::string> opt_string(const std::string &name) const;
  std::optional<int64_t> opt_int(const std::string &name) const;
  std::optional<double> opt_number(const std::string &name) const;
  std::optional<bool> opt_bool(const std::string &name) const;
  const godot_autopilot::util::JsonValue *opt_object(const std::string &name) const;
  const godot_autopilot::util::JsonValue *opt_array(const std::string &name) const;
  std::string require_string(const std::string &name) const;
  int64_t require_int(const std::string &name) const;
  double require_number(const std::string &name) const;
  bool require_bool(const std::string &name) const;
  const godot_autopilot::util::JsonValue &require_object(const std::string &name) const;
  const godot_autopilot::util::JsonValue &require_array(const std::string &name) const;
  std::string get_string(const std::string &name,
                         const std::string &fallback) const;
  int64_t get_int(const std::string &name, int64_t fallback) const;
  double get_number(const std::string &name, double fallback) const;
  bool get_bool(const std::string &name, bool fallback) const;
  void validate_declared() const;
  void reject_unknown() const;

private:
  godot_autopilot::util::JsonValue raw_;
  const std::vector<schema::ParamDef> &params_;
};

namespace util {

inline godot_autopilot::util::JsonValue arg_error_json(
    godot_autopilot::util::ErrorCode code, const std::string &message) {
  return godot_autopilot::util::ToolOutcome::failure(code, message).payload;
}

} // namespace util
} // namespace godot_autopilot

#endif