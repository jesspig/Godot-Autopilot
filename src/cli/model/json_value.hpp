#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gda {
namespace cli {
namespace model {

class JsonValue {
 public:
  enum class Type { kNull, kBool, kNumber, kString, kArray, kObject };
  using Member = std::pair<std::string, JsonValue>;
  using Array = std::vector<JsonValue>;
  using Members = std::vector<Member>;

  JsonValue();

  static JsonValue null_value();
  static JsonValue boolean(bool value);
  static JsonValue number(double value);
  static JsonValue string(std::string value);
  static JsonValue array();
  static JsonValue object();

  Type type() const;
  bool is_null() const;
  bool is_boolean() const;
  bool is_number() const;
  bool is_string() const;
  bool is_array() const;
  bool is_object() const;

  bool as_boolean() const;
  double as_number() const;
  const std::string& as_string() const;
  const Array& items() const;
  Array& items();
  const Members& members() const;
  Members& members();
  std::size_t size() const;

  const JsonValue* find(std::string_view key) const;
  void push(JsonValue value);
  void set(std::string key, JsonValue value);
  bool erase(std::string_view key);

  std::string dump_compact() const;
  std::string dump_pretty() const;

 private:
  Type type_;
  bool boolean_;
  double number_;
  std::string string_;
  Array array_;
  Members members_;
};

void write_value(std::string& out, const JsonValue& value, int indent, int depth);

}  // namespace model
}  // namespace cli
}  // namespace gda
