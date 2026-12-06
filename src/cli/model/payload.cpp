#include "model/payload.hpp"

#include <cstddef>
#include <string>
#include <string_view>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace model {
namespace {

struct RpcErrorInfo {
  bool present = false;
  bool has_code = false;
  int code = 0;
  std::string message;
  bool has_data = false;
  JsonValue data;
};

bool is_record(const JsonValue& value) { return value.is_object(); }

bool has_failure_fields(const JsonValue& record) {
  if (!record.is_object()) return false;
  if (record.find("error") != nullptr) return true;
  const JsonValue* structured = record.find("structured_error");
  if (structured != nullptr && structured->is_object()) {
    const JsonValue* code = structured->find("code");
    if (code != nullptr && code->is_string() && !code->as_string().empty()) return true;
  }
  const JsonValue* runtime_error = record.find("runtime_error");
  return runtime_error != nullptr && runtime_error->is_boolean() && runtime_error->as_boolean();
}

bool has_inner_error(const JsonValue& payload) {
  if (!payload.is_object()) return false;
  if (has_failure_fields(payload)) return true;
  const JsonValue* inner = payload.find("result");
  if (inner == nullptr) inner = payload.find("data");
  if (inner != nullptr && inner->is_object() && has_failure_fields(*inner)) return true;
  const JsonValue* results = payload.find("results");
  if (results != nullptr && results->is_array()) {
    for (const JsonValue& item : results->items()) {
      if (!item.is_object()) continue;
      const JsonValue* status = item.find("status");
      if (status != nullptr && status->is_string() && status->as_string() == "error") return true;
      if (has_failure_fields(item)) return true;
    }
  }
  return false;
}

RpcErrorInfo read_rpc_error(const JsonValue& envelope) {
  RpcErrorInfo info;
  const JsonValue* raw = envelope.find("error");
  if (raw == nullptr || raw->is_null()) return info;
  info.present = true;
  if (raw->is_string()) {
    info.message = raw->as_string();
    return info;
  }
  if (!raw->is_object()) return info;
  const JsonValue* code = raw->find("code");
  if (code != nullptr && code->is_number()) {
    info.has_code = true;
    info.code = static_cast<int>(code->as_number());
  }
  const JsonValue* message = raw->find("message");
  if (message != nullptr && message->is_string()) info.message = message->as_string();
  const JsonValue* data = raw->find("data");
  if (data != nullptr) {
    info.has_data = true;
    info.data = *data;
  }
  return info;
}

std::string trim_ascii(std::string_view text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\n' || text[begin] == '\r')) {
    ++begin;
  }
  while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\n' || text[end - 1] == '\r')) {
    --end;
  }
  return std::string(text.substr(begin, end - begin));
}

std::string format_rpc_error(const RpcErrorInfo& info) {
  const std::string trimmed = trim_ascii(info.message);
  const std::string body = trimmed.empty() ? std::string("the response carried an error envelope") : trimmed;
  std::string structured_code;
  if (info.has_data && info.data.is_object()) {
    const JsonValue* structured = info.data.find("structured_error");
    if (structured != nullptr && structured->is_object()) {
      const JsonValue* code = structured->find("code");
      if (code != nullptr && code->is_string() && !code->as_string().empty()) structured_code = code->as_string();
    }
  }
  std::string detail;
  if (info.has_code) detail += "code " + std::to_string(info.code);
  if (!structured_code.empty()) {
    if (!detail.empty()) detail += "; ";
    detail += "structured_error=" + structured_code;
  }
  const std::string suffix = detail.empty() ? std::string() : " (" + detail + ")";
  return "tool failure: " + body + suffix;
}

JsonValue redact_envelope(const JsonValue& envelope) {
  JsonValue clone = envelope;
  JsonValue* result = nullptr;
  for (JsonValue::Member& member : clone.members()) {
    if (member.first == "result") {
      result = &member.second;
      break;
    }
  }
  if (result == nullptr || !result->is_object()) return clone;
  JsonValue* content = nullptr;
  for (JsonValue::Member& member : result->members()) {
    if (member.first == "content") {
      content = &member.second;
      break;
    }
  }
  if (content == nullptr || !content->is_array()) return clone;
  for (JsonValue& item : content->items()) {
    if (!item.is_object()) continue;
    JsonValue* type = nullptr;
    JsonValue* data = nullptr;
    for (JsonValue::Member& member : item.members()) {
      if (member.first == "type") type = &member.second;
      if (member.first == "data") data = &member.second;
    }
    if (type == nullptr || data == nullptr) continue;
    if (!type->is_string() || type->as_string() != "image") continue;
    if (!data->is_string()) continue;
    *data = JsonValue::string(redact_image_data(data->as_string()));
  }
  return clone;
}

void apply_project_results(JsonValue& display) {
  if (!display.is_object()) return;
  const JsonValue* candidates[3] = {nullptr, nullptr, nullptr};
  candidates[0] = display.find("results");
  const JsonValue* result = display.find("result");
  if (result != nullptr && result->is_object()) candidates[1] = result->find("results");
  const JsonValue* data = display.find("data");
  if (data != nullptr && data->is_object()) candidates[2] = data->find("results");
  for (const JsonValue* candidate : candidates) {
    if (candidate != nullptr && candidate->is_array()) {
      display = *candidate;
      return;
    }
  }
}

}  // namespace

std::size_t base64_decoded_size(std::string_view text) {
  std::size_t symbols = 0;
  std::size_t padding = 0;
  for (const char ch : text) {
    if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') continue;
    if (ch == '=') {
      ++padding;
      continue;
    }
    ++symbols;
  }
  const std::size_t total = symbols + padding;
  const std::size_t groups = total / 4;
  const std::size_t remainder = total % 4;
  std::size_t bytes = groups * 3;
  if (remainder == 2) bytes += 1;
  if (remainder == 3) bytes += 2;
  if (padding >= 4 || padding == 0) return bytes;
  if (groups == 0) return 0;
  if (padding == 1) bytes -= 1;
  if (padding == 2) bytes -= 2;
  if (padding == 3) bytes -= 3;
  return bytes;
}

std::string redact_image_data(std::string_view base64) {
  return "<redacted " + std::to_string(base64_decoded_size(base64)) + " bytes>";
}

ExtractStatus extract_payload(const JsonValue& envelope, const ExtractOptions& options,
                              ExtractResult& result, std::string& error_message) {
  error_message.clear();
  result.display = JsonValue::null_value();
  result.tool_failed = false;
  result.failure_message.clear();

  const RpcErrorInfo rpc_error = read_rpc_error(envelope);
  if (rpc_error.present) {
    if (options.raw) {
      result.display = redact_envelope(envelope);
    } else {
      JsonValue error = JsonValue::object();
      if (rpc_error.has_code) {
        error.set("code", JsonValue::number(rpc_error.code));
      } else {
        error.set("code", JsonValue::null_value());
      }
      error.set("message", JsonValue::string(rpc_error.message));
      if (rpc_error.has_data) error.set("data", rpc_error.data);
      JsonValue display = JsonValue::object();
      display.set("error", std::move(error));
      result.display = std::move(display);
    }
    result.tool_failed = true;
    result.failure_message = format_rpc_error(rpc_error);
    return ExtractStatus::kOk;
  }

  const JsonValue* rpc_result = envelope.find("result");
  if (rpc_result == nullptr || !rpc_result->is_object()) {
    error_message = "the response has no result.content entries.";
    return ExtractStatus::kMissingContent;
  }
  const JsonValue* content = rpc_result->find("content");
  if (content == nullptr || !content->is_array() || content->size() == 0) {
    error_message = "the response has no result.content entries.";
    return ExtractStatus::kMissingContent;
  }

  JsonValue::Array text_payloads;
  JsonValue::Array image_reports;
  bool has_image_data = false;
  for (const JsonValue& item : content->items()) {
    if (!item.is_object()) continue;
    const JsonValue* type = item.find("type");
    if (type == nullptr || !type->is_string()) continue;
    if (type->as_string() == "text") {
      const JsonValue* text = item.find("text");
      if (text == nullptr || !text->is_string()) continue;
      JsonValue parsed;
      std::string parse_error;
      if (!parse_json(text->as_string(), parsed, parse_error)) {
        error_message = "the business payload is not valid JSON.";
        return ExtractStatus::kInvalidPayload;
      }
      text_payloads.push_back(std::move(parsed));
      continue;
    }
    if (type->as_string() == "image") {
      const JsonValue* data = item.find("data");
      if (data == nullptr || !data->is_string()) continue;
      has_image_data = true;
      const JsonValue* mime = item.find("mimeType");
      JsonValue report = JsonValue::object();
      report.set("mimeType", mime != nullptr && mime->is_string() ? *mime : JsonValue::string("image/png"));
      report.set("bytes", JsonValue::number(static_cast<double>(base64_decoded_size(data->as_string()))));
      report.set("saved", JsonValue::boolean(false));
      image_reports.push_back(std::move(report));
    }
  }

  JsonValue display;
  if (text_payloads.size() == 1) {
    display = std::move(text_payloads[0]);
  } else if (text_payloads.size() > 1) {
    display = JsonValue::array();
    for (JsonValue& item : text_payloads) display.push(std::move(item));
  } else if (!image_reports.empty()) {
    display = JsonValue::object();
  } else if (content->size() > 0) {
    error_message = "the response carries neither text nor image content.";
    return ExtractStatus::kNoContent;
  } else {
    error_message = "the response has no result.content entries.";
    return ExtractStatus::kMissingContent;
  }
  (void)has_image_data;

  result.tool_failed = is_record(display) && has_inner_error(display);

  if (options.project_results) apply_project_results(display);

  if (!image_reports.empty()) {
    if (display.is_object()) {
      display.set("images", [&]() {
        JsonValue array = JsonValue::array();
        for (JsonValue& item : image_reports) array.push(std::move(item));
        return array;
      }());
    } else {
      JsonValue wrapper = JsonValue::object();
      wrapper.set("result", std::move(display));
      JsonValue array = JsonValue::array();
      for (JsonValue& item : image_reports) array.push(std::move(item));
      wrapper.set("images", std::move(array));
      display = std::move(wrapper);
    }
  }

  if (options.raw) display = redact_envelope(envelope);

  result.display = std::move(display);
  return ExtractStatus::kOk;
}

}  // namespace model
}  // namespace cli
}  // namespace gda
