#include "model/json_parse.hpp"

#include <cstddef>
#include <string>
#include <string_view>

#include <rapidjson/document.h>
#include <rapidjson/error/en.h>

namespace gda {
namespace cli {
namespace model {
namespace {

constexpr int kMaxParseDepth = 256;

JsonValue convert(const rapidjson::Value& value, int depth);

JsonValue convert_object(const rapidjson::Value& value, int depth) {
  JsonValue result = JsonValue::object();
  for (auto member = value.MemberBegin(); member != value.MemberEnd(); ++member) {
    result.set(std::string(member->name.GetString(), member->name.GetStringLength()),
               convert(member->value, depth + 1));
  }
  return result;
}

JsonValue convert_array(const rapidjson::Value& value, int depth) {
  JsonValue result = JsonValue::array();
  for (auto element = value.Begin(); element != value.End(); ++element) {
    result.push(convert(*element, depth + 1));
  }
  return result;
}

JsonValue convert(const rapidjson::Value& value, int depth) {
  if (depth > kMaxParseDepth) return JsonValue::null_value();
  if (value.IsNull()) return JsonValue::null_value();
  if (value.IsBool()) return JsonValue::boolean(value.GetBool());
  if (value.IsString()) return JsonValue::string(std::string(value.GetString(), value.GetStringLength()));
  if (value.IsArray()) return convert_array(value, depth);
  if (value.IsObject()) return convert_object(value, depth);
  if (value.IsNumber()) {
    if (value.IsInt64()) return JsonValue::number(static_cast<double>(value.GetInt64()));
    if (value.IsUint64()) return JsonValue::number(static_cast<double>(value.GetUint64()));
    return JsonValue::number(value.GetDouble());
  }
  return JsonValue::null_value();
}

}  // namespace

bool parse_json(std::string_view text, JsonValue& out, std::string& error) {
  error.clear();
  if (text.size() > 64u * 1024u * 1024u) {
    error = "payload is larger than 64 MiB";
    return false;
  }
  rapidjson::Document document;
  document.Parse<rapidjson::kParseIterativeFlag | rapidjson::kParseFullPrecisionFlag | rapidjson::kParseValidateEncodingFlag>(
      text.data(), text.size());
  if (document.HasParseError()) {
    error = std::string("invalid JSON: ") +
            rapidjson::GetParseError_En(document.GetParseError()) + " at offset " +
            std::to_string(document.GetErrorOffset());
    return false;
  }
  out = convert(document, 0);
  return true;
}

}  // namespace model
}  // namespace cli
}  // namespace gda
