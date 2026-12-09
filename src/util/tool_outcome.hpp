#ifndef GODOT_AUTOPILOT_TOOL_OUTCOME_HPP
#define GODOT_AUTOPILOT_TOOL_OUTCOME_HPP

#include "util/json_value.hpp"
#include <cstddef>
#include <string>
#include <utility>

namespace godot_autopilot {
namespace util {

namespace cli_exit {
constexpr int success = 0;
constexpr int tool_failure = 1;
constexpr int transport = 2;
constexpr int usage = 3;
constexpr int confirmation_required = 4;

constexpr int interrupted = 130;
} // namespace cli_exit

enum class ErrorCode {
  none = 0,
  internal_error = 1,
  unsupported_version = 6,
  auth_failed = 7,
  instance_mismatch = 8,
  result_unknown = 9,
  cursor_expired = 10,
  export_in_progress = 11,
  main_thread_timeout = 12,
  confirmation_required = 13,
  task_not_found = 14,
  backpressure_exceeded = 15,
  digest_mismatch = 16,
  missing_parameter = 17,
  invalid_type = 18,
  unknown_parameter = 19,
};

struct ErrorCodeEntry {
  ErrorCode code;
  int numeric;
  const char *symbol;
  int cli_exit_code;
};

inline constexpr ErrorCodeEntry kErrorCodeTable[] = {
    {ErrorCode::none, 0, "none", cli_exit::success},
    {ErrorCode::internal_error, 1, "internal_error", cli_exit::tool_failure},
    {ErrorCode::unsupported_version, 6, "unsupported_version", cli_exit::transport},
    {ErrorCode::auth_failed, 7, "auth_failed", cli_exit::transport},
    {ErrorCode::instance_mismatch, 8, "instance_mismatch", cli_exit::transport},
    {ErrorCode::result_unknown, 9, "result_unknown", cli_exit::tool_failure},
    {ErrorCode::cursor_expired, 10, "cursor_expired", cli_exit::transport},
    {ErrorCode::export_in_progress, 11, "export_in_progress", cli_exit::transport},
    {ErrorCode::main_thread_timeout, 12, "main_thread_timeout", cli_exit::transport},
    {ErrorCode::confirmation_required, 13, "confirmation_required", cli_exit::confirmation_required},
    {ErrorCode::task_not_found, 14, "task_not_found", cli_exit::tool_failure},
    {ErrorCode::backpressure_exceeded, 15, "backpressure_exceeded", cli_exit::transport},
    {ErrorCode::digest_mismatch, 16, "digest_mismatch", cli_exit::tool_failure},
    {ErrorCode::missing_parameter, 17, "missing_parameter", cli_exit::tool_failure},
    {ErrorCode::invalid_type, 18, "invalid_type", cli_exit::tool_failure},
    {ErrorCode::unknown_parameter, 19, "unknown_parameter", cli_exit::tool_failure},
};

inline const ErrorCodeEntry *error_code_entry(ErrorCode code) {
  for (const ErrorCodeEntry &entry : kErrorCodeTable) {
    if (entry.code == code) {
      return &entry;
    }
  }
  return nullptr;
}

inline const char *to_string(ErrorCode code) {
  const ErrorCodeEntry *entry = error_code_entry(code);
  return entry == nullptr ? "internal_error" : entry->symbol;
}

inline ErrorCode error_code_from_string(const std::string &text) {
  for (const ErrorCodeEntry &entry : kErrorCodeTable) {
    if (text == entry.symbol) {
      return entry.code;
    }
  }
  if (text == "error" || text == "engine_error" || text == "depth_exceeded" ||
      text == "runtime_error" || text == "internal") {
    return ErrorCode::internal_error;
  }
  return text.empty() ? ErrorCode::none : ErrorCode::internal_error;
}

inline int error_code_numeric(ErrorCode code) {
  const ErrorCodeEntry *entry = error_code_entry(code);
  return entry == nullptr ? error_code_numeric(ErrorCode::internal_error) : entry->numeric;
}

inline ErrorCode error_code_from_numeric(int numeric) {
  for (const ErrorCodeEntry &entry : kErrorCodeTable) {
    if (entry.numeric == numeric) {
      return entry.code;
    }
  }
  return ErrorCode::internal_error;
}

inline int to_gcp(ErrorCode code) { return error_code_numeric(code); }

inline int to_cli_exit(ErrorCode code) {
  const ErrorCodeEntry *entry = error_code_entry(code);
  return entry == nullptr ? cli_exit::tool_failure : entry->cli_exit_code;
}

inline bool has_error_marker(const JsonValue &result) {
  return result.IsObject() &&
         (result.Find("error") != nullptr ||
          result.Find("structured_error") != nullptr ||
          result.Find("runtime_error") != nullptr);
}

inline bool is_error(const JsonValue &result) {
  if (!result.IsObject()) {
    return false;
  }
  if (const JsonValue *structured = result.Find("structured_error");
      structured != nullptr && structured->IsObject()) {
    const JsonValue *code = structured->Find("code");
    if (code != nullptr && code->IsString() && !code->GetString().empty()) {
      return true;
    }
  }
  if (const JsonValue *error = result.Find("error"); error != nullptr) {
    return !error->IsNull();
  }
  if (const JsonValue *ok = result.Find("ok"); ok != nullptr && ok->IsBool()) {
    return !ok->GetBool();
  }
  const JsonValue *runtime_error = result.Find("runtime_error");
  return runtime_error != nullptr && runtime_error->IsBool() &&
         runtime_error->GetBool();
}

struct ToolOutcome {
  bool ok = true;
  ErrorCode code = ErrorCode::none;
  std::string message;
  JsonValue details;
  bool retryable = false;
  JsonValue payload{JsonValue::object_tag};

  static ToolOutcome success(JsonValue value) {
    ToolOutcome outcome;
    outcome.payload = std::move(value);
    return outcome;
  }

  static ToolOutcome failure(ErrorCode code, std::string message,
                             bool retryable = false,
                             JsonValue details = JsonValue()) {
    ToolOutcome outcome;
    outcome.ok = false;
    outcome.code = code;
    outcome.message = std::move(message);
    outcome.details = std::move(details);
    outcome.retryable = retryable;
    outcome.payload = JsonValue(JsonValue::object_tag);
    outcome.payload["error"] = JsonValue(outcome.message);
    outcome.payload["code"] = JsonValue(to_string(outcome.code));
    outcome.payload["retryable"] = JsonValue(outcome.retryable);
    return outcome;
  }

  static ToolOutcome from_json(const JsonValue &result) {
    ToolOutcome outcome;
    outcome.payload = result;
    if (!is_error(result)) {
      return outcome;
    }
    outcome.ok = false;
    if (const JsonValue *error = result.Find("error");
        error != nullptr && error->IsString()) {
      outcome.message = error->GetString();
    } else if (const JsonValue *text = result.Find("error_message");
               text != nullptr && text->IsString()) {
      outcome.message = text->GetString();
    } else {
      outcome.message = "tool failure";
    }
    std::string symbol;
    if (const JsonValue *value = result.Find("code");
        value != nullptr && value->IsString()) {
      symbol = value->GetString();
    }
    if (const JsonValue *structured = result.Find("structured_error");
        structured != nullptr && structured->IsObject()) {
      outcome.details = *structured;
      if (const JsonValue *value = structured->Find("code");
          symbol.empty() && value != nullptr && value->IsString()) {
        symbol = value->GetString();
      }
    } else if (const JsonValue *value = result.Find("error_details");
               value != nullptr && value->IsString()) {
      outcome.details = *value;
    }
    outcome.code = symbol.empty() ? ErrorCode::internal_error
                                  : error_code_from_string(symbol);
    if (const JsonValue *value = result.Find("retryable");
        value != nullptr && value->IsBool()) {
      outcome.retryable = value->GetBool();
    }
    return outcome;
  }

  JsonValue to_json() const {
    if (ok || !payload.IsNull()) {
      return payload;
    }
    return failure(code, message, retryable, details).payload;
  }
};

} // namespace util
} // namespace godot_autopilot

#endif