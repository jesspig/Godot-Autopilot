#include "services/docs/api.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace services {
namespace docs {
namespace {

using gda::cli::model::JsonValue;

const JsonValue* member(const JsonValue& value, std::string_view key) {
  if (!value.is_object()) return nullptr;
  return value.find(key);
}

std::string string_member(const JsonValue& value, std::string_view key, const std::string& fallback) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_string()) return fallback;
  return field->as_string();
}

bool bool_member(const JsonValue& value, std::string_view key, bool fallback) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_boolean()) return fallback;
  return field->as_boolean();
}

double number_member(const JsonValue& value, std::string_view key, double fallback) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_number()) return fallback;
  return field->as_number();
}

std::string format_args(const std::vector<Argument>& args) {
  std::string out;
  for (std::size_t index = 0; index < args.size(); ++index) {
    if (index > 0) out += ", ";
    out += args[index].name + ": " + args[index].type;
  }
  return out;
}

std::vector<Argument> read_arguments(const JsonValue* value) {
  std::vector<Argument> args;
  if (value == nullptr || !value->is_array()) return args;
  for (const JsonValue& item : value->items()) {
    const std::string name = string_member(item, "name", std::string());
    if (name.empty()) continue;
    Argument argument;
    argument.name = name;
    argument.type = string_member(item, "type", "Variant");
    const JsonValue* default_value = member(item, "default_value");
    if (default_value != nullptr && default_value->is_string()) {
      argument.has_default = true;
      argument.default_value = default_value->as_string();
    }
    args.push_back(argument);
  }
  return args;
}

bool read_method(const JsonValue& value, Method& out) {
  out = Method();
  out.name = string_member(value, "name", std::string());
  if (out.name.empty()) return false;
  out.args = read_arguments(member(value, "arguments"));
  const JsonValue* return_value = member(value, "return_value");
  const std::string return_type = return_value != nullptr && return_value->is_object()
                                      ? string_member(*return_value, "type", std::string())
                                      : std::string();
  out.return_type = return_type.empty() ? string_member(value, "return_type", "void") : return_type;
  out.description = plain_text(string_member(value, "description", std::string()));
  out.is_static = bool_member(value, "is_static", false);
  out.is_virtual = bool_member(value, "is_virtual", false);
  out.is_const = bool_member(value, "is_const", false);
  out.signature = out.name + "(" + format_args(out.args) + ")";
  if (!out.return_type.empty() && out.return_type != "void") out.signature += " -> " + out.return_type;
  return true;
}

std::vector<Method> read_methods(const JsonValue* value) {
  std::vector<Method> methods;
  if (value == nullptr || !value->is_array()) return methods;
  for (const JsonValue& item : value->items()) {
    Method method;
    if (read_method(item, method)) methods.push_back(method);
  }
  return methods;
}

std::vector<Property> read_properties(const JsonValue* value) {
  std::vector<Property> properties;
  if (value == nullptr || !value->is_array()) return properties;
  for (const JsonValue& item : value->items()) {
    Property property;
    property.name = string_member(item, "name", std::string());
    if (property.name.empty()) continue;
    property.type = string_member(item, "type", "Variant");
    property.description = plain_text(string_member(item, "description", std::string()));
    property.signature = property.name + ": " + property.type;
    properties.push_back(property);
  }
  return properties;
}

std::vector<Signal> read_signals(const JsonValue* value) {
  std::vector<Signal> signals;
  if (value == nullptr || !value->is_array()) return signals;
  for (const JsonValue& item : value->items()) {
    Signal signal;
    signal.name = string_member(item, "name", std::string());
    if (signal.name.empty()) continue;
    signal.args = read_arguments(member(item, "arguments"));
    signal.description = plain_text(string_member(item, "description", std::string()));
    signal.signature = signal.name + "(" + format_args(signal.args) + ")";
    signals.push_back(signal);
  }
  return signals;
}

bool json_scalar_string(const JsonValue& value, std::string& out) {
  if (value.is_number()) {
    const double number = value.as_number();
    if (number == static_cast<double>(static_cast<long long>(number))) {
      out = std::to_string(static_cast<long long>(number));
    } else {
      out = std::to_string(number);
    }
    return true;
  }
  if (value.is_string()) {
    out = value.as_string();
    return true;
  }
  if (value.is_boolean()) {
    out = value.as_boolean() ? "true" : "false";
    return true;
  }
  if (value.is_null()) {
    out = "null";
    return true;
  }
  return false;
}

std::vector<Enum> read_enums(const JsonValue* value) {
  std::vector<Enum> enums;
  if (value == nullptr || !value->is_array()) return enums;
  for (const JsonValue& item : value->items()) {
    Enum entry;
    entry.name = string_member(item, "name", std::string());
    if (entry.name.empty()) continue;
    entry.is_bitfield = bool_member(item, "is_bitfield", false);
    const JsonValue* values = member(item, "values");
    if (values != nullptr && values->is_array()) {
      for (const JsonValue& raw : values->items()) {
        EnumValue enum_value;
        enum_value.name = string_member(raw, "name", std::string());
        if (enum_value.name.empty()) continue;
        const JsonValue* raw_value = member(raw, "value");
        enum_value.value = raw_value != nullptr ? *raw_value : JsonValue::null_value();
        enum_value.description = plain_text(string_member(raw, "description", std::string()));
        entry.values.push_back(enum_value);
      }
    }
    entry.signature = "enum " + entry.name;
    enums.push_back(entry);
  }
  return enums;
}

std::vector<Constant> read_constants(const JsonValue* value) {
  std::vector<Constant> constants;
  if (value == nullptr || !value->is_array()) return constants;
  for (const JsonValue& item : value->items()) {
    Constant constant;
    constant.name = string_member(item, "name", std::string());
    if (constant.name.empty()) continue;
    const JsonValue* raw = member(item, "value");
    constant.value = raw != nullptr ? *raw : JsonValue::null_value();
    constant.is_bitfield = bool_member(item, "is_bitfield", false);
    constant.description = plain_text(string_member(item, "description", std::string()));
    constant.signature = constant.name + " = " + stringify_value(constant.value);
    constants.push_back(constant);
  }
  return constants;
}

std::vector<Operator> read_operators(const JsonValue* value) {
  std::vector<Operator> operators;
  if (value == nullptr || !value->is_array()) return operators;
  for (const JsonValue& item : value->items()) {
    Operator op;
    op.name = string_member(item, "name", std::string());
    if (op.name.empty()) continue;
    op.right_type = string_member(item, "right_type", std::string());
    op.return_type = string_member(item, "return_type", "Variant");
    op.description = plain_text(string_member(item, "description", std::string()));
    op.signature = op.right_type.empty() ? op.name + " -> " + op.return_type
                                         : op.name + " " + op.right_type + " -> " + op.return_type;
    operators.push_back(op);
  }
  return operators;
}

std::vector<Constructor> read_constructors(const JsonValue* value, const std::string& class_name) {
  std::vector<Constructor> constructors;
  if (value == nullptr || !value->is_array()) return constructors;
  for (const JsonValue& item : value->items()) {
    Constructor constructor;
    constructor.name = class_name;
    constructor.args = read_arguments(member(item, "arguments"));
    constructor.description = plain_text(string_member(item, "description", std::string()));
    constructor.signature = class_name + "(" + format_args(constructor.args) + ")";
    constructors.push_back(constructor);
  }
  return constructors;
}

bool read_class(const JsonValue& value, bool builtin, ApiClass& out) {
  out = ApiClass();
  out.name = string_member(value, "name", std::string());
  if (out.name.empty()) return false;
  out.inherits = string_member(value, "inherits", std::string());
  out.api_type = builtin ? "builtin" : string_member(value, "api_type", "core");
  out.is_refcounted = bool_member(value, "is_refcounted", false);
  out.is_instantiable = bool_member(value, "is_instantiable", builtin);
  out.brief = plain_text(string_member(value, "brief_description", std::string()));
  out.description = plain_text(string_member(value, "description", std::string()));
  out.methods = read_methods(member(value, "methods"));
  out.properties = read_properties(member(value, "properties"));
  out.signals = read_signals(member(value, "signals"));
  out.enums = read_enums(member(value, "enums"));
  out.constants = read_constants(member(value, "constants"));
  out.operators = read_operators(member(value, "operators"));
  out.constructors = read_constructors(member(value, "constructors"), out.name);
  return true;
}

void push_entry(std::vector<Entry>& entries, EntryKind kind, const std::string& class_name,
                const std::string& name, const std::string& signature, const std::string& summary) {
  Entry entry;
  entry.kind = kind;
  entry.class_name = class_name;
  entry.name = name;
  entry.signature = signature;
  entry.summary = truncate(summary, 240);
  entries.push_back(entry);
}

void push_class_entries(std::vector<Entry>& entries, const std::vector<ApiClass>& classes) {
  for (const ApiClass& cls : classes) {
    push_entry(entries, EntryKind::kClass, cls.name, cls.name,
               cls.inherits.empty() ? "class " + cls.name : "class " + cls.name + " extends " + cls.inherits,
               cls.brief);
    for (const Method& method : cls.methods) {
      push_entry(entries, EntryKind::kMethod, cls.name, method.name, method.signature, method.description);
    }
    for (const Property& property : cls.properties) {
      push_entry(entries, EntryKind::kProperty, cls.name, property.name, property.signature,
                 property.description);
    }
    for (const Signal& signal : cls.signals) {
      push_entry(entries, EntryKind::kSignal, cls.name, signal.name, signal.signature, signal.description);
    }
    for (const Enum& item : cls.enums) {
      push_entry(entries, EntryKind::kEnum, cls.name, item.name, item.signature, item.summary());
    }
    for (const Constant& constant : cls.constants) {
      push_entry(entries, EntryKind::kConstant, cls.name, constant.name, constant.signature,
                 constant.description);
    }
  }
}

}  // namespace

std::string Enum::summary() const {
  std::string out;
  for (std::size_t index = 0; index < values.size(); ++index) {
    if (index > 0) out += ", ";
    out += values[index].name;
  }
  return out;
}

std::string plain_text(std::string_view value) {
  std::string text(value);
  std::string out;
  std::size_t index = 0;
  while (index < text.size()) {
    if (text[index] == '[') {
      const std::size_t end = text.find(']', index);
      if (end == std::string::npos) break;
      std::string inside = text.substr(index + 1, end - index - 1);
      bool closed = false;
      if (!inside.empty() && inside[0] == '/') {
        inside = inside.substr(1);
        closed = true;
      }
      const std::size_t space = inside.find(' ');
      const std::string tag = space == std::string::npos ? inside : inside.substr(0, space);
      const bool simple_tag = tag == "code" || tag == "codeblock" || tag == "i" || tag == "b" || tag == "u" ||
                              tag == "br";
      if (simple_tag) {
        out.push_back(' ');
      } else if (!closed && (tag == "param" || tag == "method" || tag == "member" || tag == "signal" ||
                             tag == "constant" || tag == "enum" || tag == "theme_item")) {
        out += space == std::string::npos ? std::string() : inside.substr(space + 1);
      } else if (!closed && !inside.empty() &&
                 ((inside[0] >= 'A' && inside[0] <= 'Z') || (inside[0] >= 'a' && inside[0] <= 'z') ||
                  inside[0] == '_' || inside[0] == '@')) {
        out += inside;
      }
      index = end + 1;
      continue;
    }
    out.push_back(text[index]);
    ++index;
  }
  std::string collapsed;
  bool in_space = false;
  for (const char ch : out) {
    const bool space = ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\f' || ch == '\v';
    if (space) {
      if (!in_space && !collapsed.empty()) collapsed.push_back(' ');
      in_space = true;
      continue;
    }
    collapsed.push_back(ch);
    in_space = false;
  }
  while (!collapsed.empty() && collapsed.back() == ' ') collapsed.pop_back();
  return collapsed;
}

std::string stringify_value(const JsonValue& value) {
  std::string scalar;
  if (json_scalar_string(value, scalar)) return scalar;
  if (value.is_array()) {
    std::string out;
    for (std::size_t index = 0; index < value.items().size(); ++index) {
      if (index > 0) out += ", ";
      out += stringify_value(value.items()[index]);
    }
    return out;
  }
  return value.dump_compact();
}

std::string truncate(std::string_view value, std::size_t limit) {
  std::size_t units = 0;
  std::size_t bytes = 0;
  std::size_t index = 0;
  while (index < value.size()) {
    const unsigned char lead = static_cast<unsigned char>(value[index]);
    std::size_t width = 1;
    std::size_t add = 1;
    if ((lead & 0x80u) == 0) {
      width = 1;
      add = 1;
    } else if ((lead & 0xE0u) == 0xC0u) {
      width = 2;
      add = 1;
    } else if ((lead & 0xF0u) == 0xE0u) {
      width = 3;
      add = 1;
    } else {
      width = 4;
      add = 2;
    }
    if (units + add > limit) break;
    units += add;
    bytes += width;
    index += width;
  }
  if (index >= value.size()) return std::string(value);
  std::string out(value.substr(0, bytes));
  while (!out.empty() && (out.back() == ' ' || out.back() == '\t' || out.back() == '\n' || out.back() == '\r')) {
    out.pop_back();
  }
  out += "\xE2\x80\xA6";
  return out;
}

std::string_view kind_name(EntryKind kind) {
  switch (kind) {
    case EntryKind::kClass: return "class";
    case EntryKind::kMethod: return "method";
    case EntryKind::kProperty: return "property";
    case EntryKind::kSignal: return "signal";
    case EntryKind::kEnum: return "enum";
    case EntryKind::kConstant: return "constant";
    case EntryKind::kUtility: return "utility";
  }
  return "class";
}

bool parse_dump(std::string_view text, ApiIndex& out, std::string& error) {
  out = ApiIndex();
  error.clear();
  JsonValue root;
  std::string parse_error;
  if (!gda::cli::model::parse_json(text, root, parse_error) || !root.is_object()) {
    error = "engine docs are not valid JSON";
    return false;
  }
  const JsonValue* header = member(root, "header");
  if (header == nullptr || !header->is_object() || member(*header, "version_major") == nullptr ||
      member(*header, "version_minor") == nullptr) {
    error = "engine docs header is missing version_major/version_minor";
    return false;
  }
  out.header.major = static_cast<int>(number_member(*header, "version_major", 0));
  out.header.minor = static_cast<int>(number_member(*header, "version_minor", 0));
  out.header.patch = static_cast<int>(number_member(*header, "version_patch", 0));
  out.header.status = string_member(*header, "version_status", "stable");
  const JsonValue* full_name = member(*header, "version_full_name");
  if (full_name != nullptr && full_name->is_string()) {
    out.header.full_name = full_name->as_string();
    out.header.has_full_name = true;
  }
  const JsonValue* classes = member(root, "classes");
  if (classes != nullptr && classes->is_array()) {
    for (const JsonValue& item : classes->items()) {
      ApiClass cls;
      if (read_class(item, false, cls)) out.classes.push_back(cls);
    }
  }
  const JsonValue* builtins = member(root, "builtin_classes");
  if (builtins != nullptr && builtins->is_array()) {
    for (const JsonValue& item : builtins->items()) {
      ApiClass cls;
      if (read_class(item, true, cls)) out.builtins.push_back(cls);
    }
  }
  const JsonValue* utility = member(root, "utility_functions");
  out.utility_functions = read_methods(utility);
  out.global_enums = read_enums(member(root, "global_enums"));
  out.global_constants = read_constants(member(root, "global_constants"));

  out.global_scope.name = "@GlobalScope";
  out.global_scope.api_type = "global";
  out.global_scope.brief = "Global scope utility functions, enums, and constants.";
  out.global_scope.methods = out.utility_functions;
  out.global_scope.enums = out.global_enums;
  out.global_scope.constants = out.global_constants;

  push_class_entries(out.entries, out.classes);
  push_class_entries(out.entries, out.builtins);
  for (const Method& method : out.utility_functions) {
    push_entry(out.entries, EntryKind::kUtility, "@GlobalScope", method.name, method.signature,
               method.description);
  }
  for (const Enum& item : out.global_enums) {
    push_entry(out.entries, EntryKind::kEnum, "@GlobalScope", item.name, item.signature, item.summary());
  }
  for (const Constant& constant : out.global_constants) {
    push_entry(out.entries, EntryKind::kConstant, "@GlobalScope", constant.name, constant.signature,
               constant.description);
  }
  return true;
}

}  // namespace docs
}  // namespace services
}  // namespace cli
}  // namespace gda
