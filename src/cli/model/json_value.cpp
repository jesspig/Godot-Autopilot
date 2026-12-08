#include "model/json_value.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include "model/json_text.hpp"

namespace gda {
namespace cli {
namespace model {
namespace {

constexpr int kMaxDumpDepth = 256;

}  // namespace

JsonValue::JsonValue() : type_(Type::kNull), boolean_(false), number_(0.0) {}

JsonValue JsonValue::null_value() { return JsonValue(); }

JsonValue JsonValue::boolean(bool value) {
  JsonValue result;
  result.type_ = Type::kBool;
  result.boolean_ = value;
  return result;
}

JsonValue JsonValue::number(double value) {
  JsonValue result;
  result.type_ = Type::kNumber;
  result.number_ = value;
  return result;
}

JsonValue JsonValue::string(std::string value) {
  JsonValue result;
  result.type_ = Type::kString;
  result.string_ = std::move(value);
  return result;
}

JsonValue JsonValue::array() {
  JsonValue result;
  result.type_ = Type::kArray;
  return result;
}

JsonValue JsonValue::object() {
  JsonValue result;
  result.type_ = Type::kObject;
  return result;
}

JsonValue::Type JsonValue::type() const { return type_; }

bool JsonValue::is_null() const { return type_ == Type::kNull; }
bool JsonValue::is_boolean() const { return type_ == Type::kBool; }
bool JsonValue::is_number() const { return type_ == Type::kNumber; }
bool JsonValue::is_string() const { return type_ == Type::kString; }
bool JsonValue::is_array() const { return type_ == Type::kArray; }
bool JsonValue::is_object() const { return type_ == Type::kObject; }

bool JsonValue::as_boolean() const { return boolean_; }
double JsonValue::as_number() const { return number_; }
const std::string& JsonValue::as_string() const { return string_; }
const JsonValue::Array& JsonValue::items() const { return array_; }
JsonValue::Array& JsonValue::items() { return array_; }
const JsonValue::Members& JsonValue::members() const { return members_; }
JsonValue::Members& JsonValue::members() { return members_; }

std::size_t JsonValue::size() const {
  if (type_ == Type::kArray) return array_.size();
  if (type_ == Type::kObject) return members_.size();
  return 0;
}

const JsonValue* JsonValue::find(std::string_view key) const {
  for (const Member& member : members_) {
    if (member.first == key) return &member.second;
  }
  return nullptr;
}

void JsonValue::push(JsonValue value) { array_.push_back(std::move(value)); }

void JsonValue::set(std::string key, JsonValue value) {
  for (Member& member : members_) {
    if (member.first == key) {
      member.second = std::move(value);
      return;
    }
  }
  members_.emplace_back(std::move(key), std::move(value));
}

bool JsonValue::erase(std::string_view key) {
  for (std::size_t index = 0; index < members_.size(); ++index) {
    if (members_[index].first == key) {
      members_.erase(members_.begin() + static_cast<std::ptrdiff_t>(index));
      return true;
    }
  }
  return false;
}

std::string JsonValue::dump_compact() const {
  std::string out;
  write_value(out, *this, -1, 0);
  return out;
}

std::string JsonValue::dump_pretty() const {
  std::string out;
  write_value(out, *this, 2, 0);
  return out;
}

void write_value(std::string& out, const JsonValue& value, int indent, int depth) {
  if (depth > kMaxDumpDepth) {
    json::append_null(out);
    return;
  }
  switch (value.type()) {
    case JsonValue::Type::kNull:
      json::append_null(out);
      return;
    case JsonValue::Type::kBool:
      json::append_bool(out, value.as_boolean());
      return;
    case JsonValue::Type::kNumber:
      json::append_double(out, value.as_number());
      return;
    case JsonValue::Type::kString:
      json::append_string(out, value.as_string());
      return;
    case JsonValue::Type::kArray: {
      const JsonValue::Array& items = value.items();
      if (items.empty()) {
        out += "[]";
        return;
      }
      out += '[';
      const bool pretty = indent >= 0;
      for (std::size_t index = 0; index < items.size(); ++index) {
        if (index > 0) out += pretty ? "," : ",";
        if (pretty) {
          out += '\n';
          out.append(static_cast<std::size_t>((depth + 1) * indent), ' ');
        }
        write_value(out, items[index], indent, depth + 1);
      }
      if (pretty) {
        out += '\n';
        out.append(static_cast<std::size_t>(depth * indent), ' ');
      }
      out += ']';
      return;
    }
    case JsonValue::Type::kObject: {
      const JsonValue::Members& members = value.members();
      if (members.empty()) {
        out += "{}";
        return;
      }
      out += '{';
      const bool pretty = indent >= 0;
      for (std::size_t index = 0; index < members.size(); ++index) {
        if (index > 0) out += ',';
        if (pretty) {
          out += '\n';
          out.append(static_cast<std::size_t>((depth + 1) * indent), ' ');
        }
        json::append_string(out, members[index].first);
        out += pretty ? ": " : ":";
        write_value(out, members[index].second, indent, depth + 1);
      }
      if (pretty) {
        out += '\n';
        out.append(static_cast<std::size_t>(depth * indent), ' ');
      }
      out += '}';
      return;
    }
  }
}

}  // namespace model
}  // namespace cli
}  // namespace gda
