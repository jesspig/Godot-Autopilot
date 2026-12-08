#include "app/commands/domain_params.hpp"

#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

bool parse_number(std::string_view text, double& out) {
  const std::string trimmed(text);
  if (trimmed.empty()) return false;
  char* end = nullptr;
  const double value = std::strtod(trimmed.c_str(), &end);
  if (end == nullptr || *end != '\0') return false;
  out = value;
  return true;
}

bool parse_json_text(const std::string& text, JsonValue& out, std::string& error) {
  if (!gda::cli::model::parse_json(text, out, error)) {
    error = "invalid JSON argument: " + error;
    return false;
  }
  return true;
}

struct FlagValue {
  bool present = false;
  spec::FlagType type = spec::FlagType::kString;
  bool boolean = false;
  double number = 0.0;
  std::string text;
};

FlagValue read_flag(const spec::OptionsView& options, const std::string& name) {
  FlagValue out;
  const std::vector<spec::OptionValue>& values = options.values();
  for (std::size_t index = values.size(); index > 0; --index) {
    const spec::OptionValue& value = values[index - 1];
    if (value.name != name) continue;
    out.present = true;
    out.type = value.type;
    out.boolean = value.boolean;
    out.number = value.number;
    out.text = value.text;
    return out;
  }
  return out;
}

std::string flag_text(const FlagValue& value) {
  if (value.type == spec::FlagType::kNumber) return JsonValue::number(value.number).dump_compact();
  return value.text;
}

bool flag_truthy(const FlagValue& value) {
  if (!value.present) return false;
  if (value.type == spec::FlagType::kBoolean) return value.boolean;
  return value.text == "true" || value.text == "1" || value.text == "yes";
}

void set_param(std::vector<services::gcp::RequestParam>& out, const std::string& key, const std::string& value) {
  for (services::gcp::RequestParam& existing : out) {
    if (existing.key == key) {
      existing.value = value;
      return;
    }
  }
  services::gcp::RequestParam param;
  param.key = key;
  param.value = value;
  out.push_back(std::move(param));
}

void add_string(std::vector<services::gcp::RequestParam>& out, const std::string& key, const std::string& text) {
  set_param(out, key, text);
}

void add_json(std::vector<services::gcp::RequestParam>& out, const std::string& key, const JsonValue& value) {
  set_param(out, key, value.is_string() ? value.as_string() : value.dump_compact());
  for (services::gcp::RequestParam& existing : out) {
    if (existing.key != key) continue;
    existing.typed_value = value.dump_compact();
    return;
  }
}

bool merge_args(const spec::OptionsView& options, std::vector<services::gcp::RequestParam>& out,
                std::string& error) {
  std::string text;
  if (options.option_text("argsJson", text) && !text.empty()) {
  } else {
    std::string file;
    if (!options.option_text("argsFile", file) || file.empty()) return true;
    if (file == "-") {
      if (!gda::cli::platform::read_stdin_all(text, error)) return false;
    } else if (!gda::cli::platform::fs_read_file(file, text, error)) {
      error = "cannot read --args-file: " + error;
      return false;
    }
  }
  JsonValue parsed;
  if (!parse_json_text(text, parsed, error)) return false;
  if (!parsed.is_object()) {
    error = "--args/--args-file must be a JSON object.";
    return false;
  }
  for (const auto& member : parsed.members()) {
    add_json(out, member.first, member.second);
  }
  return true;
}

}  // namespace

std::string domain_tool_name(const spec::OptionsView& options, const DomainMapping& mapping) {
  if (mapping.alt_tool != nullptr && mapping.alt_flag != nullptr &&
      flag_truthy(read_flag(options, mapping.alt_flag))) {
    return std::string(mapping.alt_tool);
  }
  return mapping.tool == nullptr ? std::string() : std::string(mapping.tool);
}

bool build_domain_params(const spec::OptionsView& options, const DomainMapping& mapping,
                         const std::vector<std::string>& positional,
                         std::vector<services::gcp::RequestParam>& out, std::string& error) {
  out.clear();
  error.clear();
  std::string action = mapping.action == nullptr ? std::string() : std::string(mapping.action);
  if (mapping.conditional_flag != nullptr && mapping.conditional_action != nullptr &&
      read_flag(options, mapping.conditional_flag).present) {
    action = mapping.conditional_action;
  }
  for (std::size_t index = 0; index < mapping.param_count; ++index) {
    const DomainParam& param = mapping.params[index];
    if (param.source == DomainParam::Source::kMergeArgs) {
      if (!merge_args(options, out, error)) return false;
      continue;
    }
    const std::string key = param.key == nullptr ? std::string() : std::string(param.key);
    if (param.source == DomainParam::Source::kConstant) {
      JsonValue value;
      if (!parse_json_text(param.constant == nullptr ? std::string("null") : std::string(param.constant), value,
                           error)) {
        return false;
      }
      add_json(out, key, value);
      continue;
    }
    if (param.source == DomainParam::Source::kPositional) {
      const std::size_t position = static_cast<std::size_t>(param.positional);
      if (position >= positional.size()) continue;
      add_string(out, key, positional[position]);
      continue;
    }
    const std::string flag(param.flag);
    const FlagValue raw = read_flag(options, flag);
    if (param.value == DomainParam::Value::kBoolean || param.value == DomainParam::Value::kBooleanFalse) {
      if (!flag_truthy(raw)) continue;
      add_json(out, key, JsonValue::boolean(param.value == DomainParam::Value::kBoolean));
      continue;
    }
    if (param.source == DomainParam::Source::kAppendArray) {
      const std::string append_text = flag_text(raw);
      if (append_text.empty()) continue;
      JsonValue appended = JsonValue::string(append_text);
      bool replaced = false;
      for (services::gcp::RequestParam& existing : out) {
        if (existing.key != key) continue;
        JsonValue current;
        if (!parse_json_text(existing.value, current, error)) return false;
        if (!current.is_array()) {
          current = JsonValue::array();
          current.push(JsonValue::string(existing.value));
        }
        current.push(appended);
        existing.value = current.dump_compact();
        replaced = true;
        break;
      }
      if (!replaced) {
        JsonValue array = JsonValue::array();
        array.push(appended);
        add_json(out, key, array);
      }
      continue;
    }
    if (param.source == DomainParam::Source::kSpreadFlag) {
      const std::string spread_text = flag_text(raw);
      if (spread_text.empty()) continue;
      JsonValue spread;
      if (!parse_json_text(spread_text, spread, error)) return false;
      if (spread.is_object()) {
        for (const auto& member : spread.members()) add_json(out, member.first, member.second);
      } else {
        add_json(out, key, spread);
      }
      continue;
    }
    const std::string text = flag_text(raw);
    if (text.empty()) {
      if (param.value == DomainParam::Value::kNumberDefault && param.constant != nullptr) {
        double fallback = 0.0;
        if (!parse_number(param.constant, fallback)) {
          error = "invalid default for " + key;
          return false;
        }
        add_json(out, key, JsonValue::number(fallback));
      }
      continue;
    }
    if (param.value == DomainParam::Value::kNumber || param.value == DomainParam::Value::kSeconds ||
        param.value == DomainParam::Value::kNumberDefault) {
      double number = 0.0;
      if (!parse_number(text, number)) {
        error = "option " + flag + " requires a number, got: " + text;
        return false;
      }
      if (param.value == DomainParam::Value::kSeconds) number *= 1000.0;
      add_json(out, key, JsonValue::number(number));
      continue;
    }
    if (param.value == DomainParam::Value::kJson) {
      JsonValue value;
      if (!parse_json_text(text, value, error)) return false;
      add_json(out, key, value);
      continue;
    }
    add_string(out, key, text);
  }
  if (!action.empty()) add_string(out, "action", action);
  return true;
}

const DomainMapping* find_domain_mapping(std::string_view path) {
  const DomainMapping* special = find_special_domain_mapping(path);
  if (special != nullptr) return special;
  return find_generated_domain_mapping(path);
}

}  // namespace app
}  // namespace cli
}  // namespace gda
