#include "model/envelope.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include "model/exit_codes.hpp"
#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace model {
namespace {

JsonValue meta_value(const EnvelopeMeta& meta) {
  JsonValue result = JsonValue::object();
  result.set("request_id", JsonValue::string(meta.request_id));
  result.set("instance_id", JsonValue::string(meta.instance_id));
  result.set("project", JsonValue::string(meta.project));
  result.set("duration_ms", JsonValue::number(meta.duration_ms));
  for (const std::pair<std::string, JsonValue>& member : meta.extra) {
    result.set(member.first, member.second);
  }
  return result;
}

JsonValue error_value(ExitCode code, std::string_view message, bool request_sent,
                      std::string_view suggestion, const JsonValue* details) {
  JsonValue error = JsonValue::object();
  error.set("code", JsonValue::string(std::string(error_code_name(code))));
  error.set("message", JsonValue::string(std::string(message)));
  error.set("retryable", JsonValue::boolean(code == ExitCode::kTransport));
  error.set("request_sent", JsonValue::boolean(request_sent));
  if (!suggestion.empty()) error.set("suggestion", JsonValue::string(std::string(suggestion)));
  if (details != nullptr && details->is_object()) {
    for (const JsonValue::Member& member : details->members()) {
      error.set(member.first, member.second);
    }
  }
  return error;
}

JsonValue normalize_error(const JsonValue& value, bool ok) {
  if (value.is_null()) {
    if (ok) return JsonValue::null_value();
    JsonValue fallback = JsonValue::object();
    fallback.set("code", JsonValue::string(std::string(error_code_name(ExitCode::kToolFailure))));
    fallback.set("message", JsonValue::string("tool failure"));
    fallback.set("retryable", JsonValue::boolean(false));
    fallback.set("request_sent", JsonValue::boolean(false));
    return fallback;
  }
  if (value.is_string()) {
    JsonValue result = JsonValue::object();
    const ExitCode code = ok ? ExitCode::kSuccess : ExitCode::kToolFailure;
    result.set("code", JsonValue::string(std::string(error_code_name(code))));
    result.set("message", value);
    result.set("retryable", JsonValue::boolean(false));
    result.set("request_sent", JsonValue::boolean(false));
    return result;
  }
  if (!value.is_object()) return JsonValue::null_value();
  const ExitCode fallback_code = ok ? ExitCode::kSuccess : ExitCode::kToolFailure;
  const JsonValue* raw_code = value.find("code");
  const JsonValue* raw_message = value.find("message");
  const JsonValue* retryable = value.find("retryable");
  const JsonValue* request_sent = value.find("request_sent");
  const JsonValue* request_sent_camel = value.find("requestSent");
  const JsonValue* suggestion = value.find("suggestion");
  JsonValue result = JsonValue::object();
  if (raw_code != nullptr && raw_code->is_string() && !raw_code->as_string().empty()) {
    result.set("code", *raw_code);
  } else {
    result.set("code", JsonValue::string(std::string(error_code_name(fallback_code))));
  }
  result.set("message", raw_message != nullptr && raw_message->is_string() ? *raw_message : JsonValue::string(""));
  result.set("retryable", JsonValue::boolean(retryable != nullptr && retryable->is_boolean() && retryable->as_boolean()));
  const bool sent = (request_sent != nullptr && request_sent->is_boolean() && request_sent->as_boolean()) ||
                    (request_sent_camel != nullptr && request_sent_camel->is_boolean() && request_sent_camel->as_boolean());
  result.set("request_sent", JsonValue::boolean(sent));
  if (suggestion != nullptr && suggestion->is_string()) result.set("suggestion", *suggestion);
  for (const JsonValue::Member& member : value.members()) {
    if (member.first == "code" || member.first == "message" || member.first == "retryable" ||
        member.first == "request_sent" || member.first == "requestSent" || member.first == "suggestion") {
      continue;
    }
    result.set(member.first, member.second);
  }
  return result;
}

bool is_control_key(std::string_view key) {
  return key == "schema_version" || key == "ok" || key == "command" || key == "data" ||
         key == "error" || key == "meta" || key == "warnings";
}

}  // namespace

JsonValue success_envelope(std::string_view command, JsonValue data, const EnvelopeMeta& meta,
                           JsonValue warnings) {
  JsonValue envelope = JsonValue::object();
  envelope.set("schema_version", JsonValue::number(1));
  envelope.set("ok", JsonValue::boolean(true));
  envelope.set("command", JsonValue::string(std::string(command)));
  envelope.set("data", std::move(data));
  envelope.set("error", JsonValue::null_value());
  envelope.set("meta", meta_value(meta));
  envelope.set("warnings", std::move(warnings));
  return envelope;
}

JsonValue failure_envelope(std::string_view command, ExitCode code, std::string_view message,
                           bool request_sent, std::string_view suggestion, const JsonValue* details,
                           const EnvelopeMeta& meta) {
  JsonValue envelope = JsonValue::object();
  envelope.set("schema_version", JsonValue::number(1));
  envelope.set("ok", JsonValue::boolean(false));
  envelope.set("command", JsonValue::string(std::string(command)));
  envelope.set("data", JsonValue::null_value());
  envelope.set("error", error_value(code, message, request_sent, suggestion, details));
  envelope.set("meta", meta_value(meta));
  envelope.set("warnings", JsonValue::array());
  return envelope;
}

bool is_envelope_like(const JsonValue& value) {
  return value.is_object() && value.find("schema_version") != nullptr && value.find("ok") != nullptr;
}

JsonValue normalize_envelope(const JsonValue& payload, std::string_view command,
                             const EnvelopeMeta& meta, bool ok) {
  if (is_envelope_like(payload)) {
    const JsonValue* raw_ok = payload.find("ok");
    const bool normalized_ok = raw_ok != nullptr && raw_ok->is_boolean() ? raw_ok->as_boolean() : ok;
    const JsonValue* raw_command = payload.find("command");
    const std::string resolved_command =
        raw_command != nullptr && raw_command->is_string() && !raw_command->as_string().empty()
            ? raw_command->as_string()
            : std::string(command);
    JsonValue residual = JsonValue::object();
    for (const JsonValue::Member& member : payload.members()) {
      if (!is_control_key(member.first)) residual.set(member.first, member.second);
    }
    JsonValue data = JsonValue::null_value();
    const JsonValue* raw_data = payload.find("data");
    if (raw_data != nullptr) {
      data = *raw_data;
    } else if (residual.size() > 0) {
      data = residual;
    }
    const JsonValue* raw_schema = payload.find("schema_version");
    const JsonValue* raw_error = payload.find("error");
    const JsonValue* raw_meta = payload.find("meta");
    const JsonValue* raw_warnings = payload.find("warnings");
    JsonValue envelope = JsonValue::object();
    envelope.set("schema_version",
                 raw_schema != nullptr && raw_schema->is_number() ? *raw_schema : JsonValue::number(1));
    envelope.set("ok", JsonValue::boolean(normalized_ok));
    envelope.set("command", JsonValue::string(resolved_command));
    envelope.set("data", std::move(data));
    envelope.set("error", normalize_error(raw_error == nullptr ? JsonValue::null_value() : *raw_error,
                                          normalized_ok));
    JsonValue merged = meta_value(meta);
    if (raw_meta != nullptr && raw_meta->is_object()) {
      for (const JsonValue::Member& member : raw_meta->members()) merged.set(member.first, member.second);
    }
    envelope.set("meta", std::move(merged));
    envelope.set("warnings",
                 raw_warnings != nullptr && raw_warnings->is_array() ? *raw_warnings : JsonValue::array());
    return envelope;
  }
  if (ok) return success_envelope(command, payload, meta, JsonValue::array());
  const std::string message = payload.is_string() ? payload.as_string() : std::string("tool failure");
  return failure_envelope(command, ExitCode::kToolFailure, message, false, std::string_view(), nullptr, meta);
}

std::string render_json(const JsonValue& value, bool pretty) {
  return pretty ? value.dump_pretty() : value.dump_compact();
}

std::string hardcoded_failure_envelope() {
  return "{\"schema_version\":1,\"ok\":false,\"command\":\"\",\"data\":null,\"error\":{\"code\":"
         "\"TOOL_FAILURE\",\"message\":\"render failed\",\"retryable\":false,\"request_sent\":false},"
         "\"meta\":{},\"warnings\":[]}";
}

}  // namespace model
}  // namespace cli
}  // namespace gda
