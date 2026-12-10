#include "services/gcp/request.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>
#include "model/json_members.hpp"
#include "model/json_parse.hpp"
#include "model/json_text.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"

namespace gda {
namespace cli {
namespace services {
namespace gcp {
namespace {

using gda::cli::model::JsonValue;
using gda::cli::model::number_member;
using gda::cli::model::string_member;

std::string hex64(std::uint64_t value) {
  constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  for (int shift = 60; shift >= 0; shift -= 4) {
    out.push_back(kDigits[(value >> shift) & 0xFull]);
  }
  return out;
}

std::uint64_t random_u64() {
  std::uint64_t value = 0;
  if (!gda::cli::platform::crypto_random_bytes(&value, sizeof(value))) {
    throw std::runtime_error("cannot obtain cryptographically secure random bytes for traceparent");
  }
  return value;
}

std::string quote(std::string_view text) {
  std::string out;
  gda::cli::json::append_string(out, text);
  return out;
}

const JsonValue* member(const JsonValue& value, std::string_view key) {
  if (!value.is_object()) return nullptr;
  return value.find(key);
}

}  // namespace

std::string make_traceparent() {
  return "00-" + hex64(random_u64()) + hex64(random_u64()) + "-" + hex64(random_u64()) + "-01";
}

std::string build_request_frame(std::string_view method, const std::vector<RequestParam>& params,
                                std::string_view instance_id, int timeout_millis, std::string_view id) {
  std::string frame = "{\"v\":1,\"kind\":\"request\",\"id\":";
  frame += quote(id);
  frame += ",\"instance_id\":";
  frame += quote(instance_id);
  frame += ",\"method\":";
  frame += quote(method);
  frame += ",\"params\":[";
  std::vector<RequestParam> sorted = params;
  for (std::size_t outer = 0; outer < sorted.size(); ++outer) {
    for (std::size_t inner = outer + 1; inner < sorted.size(); ++inner) {
      if (sorted[inner].key < sorted[outer].key) {
        const RequestParam swap = sorted[outer];
        sorted[outer] = sorted[inner];
        sorted[inner] = swap;
      }
    }
  }
  for (std::size_t index = 0; index < sorted.size(); ++index) {
    if (index > 0) frame.push_back(',');
    frame += "{\"key\":";
    frame += quote(sorted[index].key);
    frame += ",\"value\":";
    frame += quote(sorted[index].value);
    if (!sorted[index].typed_value.empty()) {
      frame += ",\"typed_value\":";
      frame += sorted[index].typed_value;
    }
    frame += "}";
  }
  frame += "],\"trace\":{\"traceparent\":";
  frame += quote(make_traceparent());
  frame += "},\"deadline_ms\":";
  frame += std::to_string(timeout_millis);
  frame += "}";
  return frame;
}

bool parse_response(std::string_view frame, Response& out) {
  out = Response();
  std::string error;
  if (!gda::cli::model::parse_json(frame, out.payload, error)) return false;
  out.status = string_member(out.payload, "status");
  out.method = string_member(out.payload, "method");
  out.error = static_cast<int>(number_member(out.payload, "error"));
  out.error_message = string_member(out.payload, "error_message");
  return true;
}

bool extract_result(const Response& response, JsonValue& out) {
  const JsonValue* params = member(response.payload, "params");
  if (params == nullptr || !params->is_array()) return false;
  for (const JsonValue& item : params->items()) {
    if (!item.is_object()) continue;
    const JsonValue* key = item.find("key");
    if (key == nullptr || !key->is_string() || key->as_string() != "result") continue;
    const JsonValue* value = item.find("value");
    if (value == nullptr || !value->is_string()) return false;
    std::string error;
    return gda::cli::model::parse_json(value->as_string(), out, error);
  }
  return false;
}

bool response_failed(const Response& response, std::string& message) {
  if (response.status == "ok" || response.status == "pending") return false;
  message = "native request " + (response.method.empty() ? std::string("call") : response.method) + " failed (status " +
            (response.status.empty() ? std::string("unknown") : response.status) + ", code " +
            std::to_string(response.error) + ")" +
            (response.error_message.empty() ? "" : ": " + response.error_message) + ".";
  return true;
}

}  // namespace gcp
}  // namespace services
}  // namespace cli
}  // namespace gda
