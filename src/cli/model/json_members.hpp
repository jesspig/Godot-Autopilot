#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace model {

inline const JsonValue* json_member(const JsonValue& value, std::string_view key) {
  if (!value.is_object()) return nullptr;
  return value.find(key);
}

inline std::string string_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = json_member(value, key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

inline std::string string_member(const JsonValue& value, std::string_view key,
                                 const std::string& fallback) {
  const JsonValue* field = json_member(value, key);
  if (field == nullptr || !field->is_string()) return fallback;
  return field->as_string();
}

inline double number_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = json_member(value, key);
  if (field == nullptr || !field->is_number()) return 0.0;
  return field->as_number();
}

inline double number_member(const JsonValue& value, std::string_view key, double fallback) {
  const JsonValue* field = json_member(value, key);
  if (field == nullptr || !field->is_number()) return fallback;
  return field->as_number();
}

inline std::int64_t integer_member(const JsonValue& value, std::string_view key,
                                   std::int64_t fallback) {
  const JsonValue* field = json_member(value, key);
  if (field == nullptr || !field->is_number()) return fallback;
  return static_cast<std::int64_t>(field->as_number());
}

inline bool bool_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = json_member(value, key);
  return field != nullptr && field->is_boolean() && field->as_boolean();
}

inline bool bool_member(const JsonValue& value, std::string_view key, bool fallback) {
  const JsonValue* field = json_member(value, key);
  if (field == nullptr || !field->is_boolean()) return fallback;
  return field->as_boolean();
}

inline bool bool_member_found(const JsonValue& value, std::string_view key, bool& found) {
  const JsonValue* field = json_member(value, key);
  if (field == nullptr || !field->is_boolean()) {
    found = false;
    return false;
  }
  found = true;
  return field->as_boolean();
}

inline std::string text_field(const JsonValue& value, std::string_view key) {
  return string_member(value, key);
}

inline double number_field(const JsonValue& value, std::string_view key) {
  return number_member(value, key);
}

inline bool bool_field(const JsonValue& value, std::string_view key, bool& out) {
  return bool_member_found(value, key, out);
}

inline std::string integer_text(double value) {
  return std::to_string(static_cast<long long>(value));
}

}  // namespace model
}  // namespace cli
}  // namespace gda
