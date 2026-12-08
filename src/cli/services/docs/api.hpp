#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace services {
namespace docs {

enum class EntryKind { kClass, kMethod, kProperty, kSignal, kEnum, kConstant, kUtility };

struct Argument {
  std::string name;
  std::string type;
  bool has_default = false;
  std::string default_value;
};

struct Method {
  std::string name;
  std::vector<Argument> args;
  std::string return_type;
  std::string description;
  bool is_static = false;
  bool is_virtual = false;
  bool is_const = false;
  std::string signature;
};

struct Property {
  std::string name;
  std::string type;
  std::string description;
  std::string signature;
};

struct Signal {
  std::string name;
  std::vector<Argument> args;
  std::string description;
  std::string signature;
};

struct EnumValue {
  std::string name;
  model::JsonValue value;
  std::string description;
};

struct Enum {
  std::string name;
  bool is_bitfield = false;
  std::vector<EnumValue> values;
  std::string signature;
  std::string summary() const;
};

struct Constant {
  std::string name;
  model::JsonValue value;
  bool is_bitfield = false;
  std::string description;
  std::string signature;
};

struct Operator {
  std::string name;
  std::string right_type;
  std::string return_type;
  std::string description;
  std::string signature;
};

struct Constructor {
  std::string name;
  std::vector<Argument> args;
  std::string description;
  std::string signature;
};

struct ApiClass {
  std::string name;
  std::string inherits;
  std::string api_type;
  bool is_refcounted = false;
  bool is_instantiable = false;
  std::string brief;
  std::string description;
  std::vector<Method> methods;
  std::vector<Property> properties;
  std::vector<Signal> signals;
  std::vector<Enum> enums;
  std::vector<Constant> constants;
  std::vector<Operator> operators;
  std::vector<Constructor> constructors;
};

struct Entry {
  EntryKind kind = EntryKind::kClass;
  std::string class_name;
  std::string name;
  std::string signature;
  std::string summary;
};

struct ApiHeader {
  int major = 0;
  int minor = 0;
  int patch = 0;
  std::string status = "stable";
  std::string full_name;
  bool has_full_name = false;
};

struct ApiIndex {
  ApiHeader header;
  std::vector<ApiClass> classes;
  std::vector<ApiClass> builtins;
  std::vector<Method> utility_functions;
  std::vector<Enum> global_enums;
  std::vector<Constant> global_constants;
  ApiClass global_scope;
  std::vector<Entry> entries;
};

std::string plain_text(std::string_view value);
std::string stringify_value(const model::JsonValue& value);
std::string truncate(std::string_view value, std::size_t limit);
std::string_view kind_name(EntryKind kind);
bool parse_dump(std::string_view text, ApiIndex& out, std::string& error);

}  // namespace docs
}  // namespace services
}  // namespace cli
}  // namespace gda
