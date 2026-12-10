#include "support/tool_catalog_baseline.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <set>
#include <string>

#include "util/json_value.hpp"

namespace {

std::filesystem::path find_baseline_path() {
  std::filesystem::path current = std::filesystem::current_path();
  while (true) {
    const std::filesystem::path candidate =
        current / "tests" / "data" / "tool_catalog_baseline.json";
    if (std::filesystem::exists(candidate)) {
      return candidate;
    }
    if (!current.has_parent_path()) {
      break;
    }
    const std::filesystem::path parent = current.parent_path();
    if (parent == current) {
      break;
    }
    current = parent;
  }
  throw std::runtime_error(
      "tool_catalog_baseline.json not found from " +
      std::filesystem::current_path().string());
}

const godot_autopilot::util::JsonValue *require_member(
    const godot_autopilot::util::JsonValue &value, const char *key, const char *context) {
  const godot_autopilot::util::JsonValue *found = value.Find(key);
  if (found == nullptr) {
    throw std::runtime_error(std::string("tool catalog baseline ") + context + 
                             " is missing " + key);
  }
  return found;
}

gda_test::ToolCatalogRecord parse_record(const godot_autopilot::util::JsonValue &value) {
  gda_test::ToolCatalogRecord record;
  const auto *name = require_member(value, "name", "tool record");
  const auto *category = require_member(value, "category", "tool record");
  const auto *side = require_member(value, "side_effect", "tool record");
  if (!name->IsString() || !category->IsString() || !side->IsString()) {
    throw std::runtime_error("tool catalog baseline tool record has non-string fields");
  }
  record.name = name->GetString();
  record.category = category->GetString();
  record.side_effect = side->GetString();
  const auto *domain = value.Find("domain");
  if (domain != nullptr && domain->IsString()) record.domain = domain->GetString();
  const auto *flags = value.Find("flags");
  if (flags != nullptr && flags->IsArray()) {
    for (const auto &flag : flags->GetArray()) {
      if (flag.IsString()) record.flags.push_back(flag.GetString());
    }
  }
  const auto *count = value.Find("param_count");
  if (count != nullptr && count->IsInt()) record.param_count = static_cast<int>(count->GetInt());
  const auto *schema = value.Find("has_action_schema");
  if (schema != nullptr && schema->IsBool()) record.has_action_schema = schema->GetBool();
  return record;
}

std::size_t require_int(const godot_autopilot::util::JsonValue &root, const char *key) {
  const godot_autopilot::util::JsonValue *value = root.Find(key);
  if (value == nullptr || !value->IsInt() || value->GetInt() < 0) {
    throw std::runtime_error(
        std::string("tool catalog baseline requires a non-negative integer: ") +
        key);
  }
  return static_cast<std::size_t>(value->GetInt());
}

} // namespace

namespace gda_test {

const ToolCatalogBaseline &load_tool_catalog_baseline() {
  static const ToolCatalogBaseline baseline = [] {
    const std::filesystem::path path = find_baseline_path();
    std::ifstream input(path, std::ios::binary);
    if (!input) {
      throw std::runtime_error("failed to open tool catalog baseline: " +
                               path.string());
    }
    const std::string text((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
    godot_autopilot::util::JsonValue root;
    try {
      root = godot_autopilot::util::JsonValue::Parse(text);
    } catch (const std::exception &ex) {
      throw std::runtime_error("failed to parse tool catalog baseline " +
                               path.string() + ": " + ex.what());
    }
    if (!root.IsObject()) {
      throw std::runtime_error("tool catalog baseline root is not an object: " +
                               path.string());
    }
    ToolCatalogBaseline result;
    result.expected_catalog_total = require_int(root, "catalog_total");
    result.expected_non_empty = require_int(root, "schema_non_empty");
    result.expected_empty = require_int(root, "schema_empty");
    result.expected_alias_count = require_int(root, "alias_count");
    result.schema_version = static_cast<int>(require_int(root, "schema"));
    const auto *tools = require_member(root, "tools", "root");
    if (!tools->IsArray()) throw std::runtime_error("tool catalog baseline tools is not an array");
    for (const auto &tool : tools->GetArray()) result.tools.push_back(parse_record(tool));
    std::string error;
    if (!validate_tool_catalog_baseline(result, error)) throw std::runtime_error(error);
    return result;
  }();
  return baseline;
}


bool validate_tool_catalog_baseline(const ToolCatalogBaseline &baseline, std::string &error) {
  if (baseline.schema_version != kToolCatalogBaselineSchema) {
    error = "tool catalog baseline schema " + std::to_string(baseline.schema_version) +
            " != " + std::to_string(kToolCatalogBaselineSchema);
    return false;
  }
  static const std::set<std::string> allowed_side_effects = {
      "None", "WritesScene", "Destructive", "ModifiesWindow", "WritesFile",
      "WritesConfig", "CodeExecute", "ShowsAlert", "Process", "GameRuntime"};
  std::set<std::string> names;
  for (const auto &record : baseline.tools) {
    if (record.name.empty() || record.category.empty() || record.side_effect.empty()) {
      error = "tool catalog baseline record has empty fields: " + record.name;
      return false;
    }
    if (allowed_side_effects.find(record.side_effect) == allowed_side_effects.end()) {
      error = "tool catalog baseline has unknown side_effect: " + record.side_effect;
      return false;
    }
    if (!names.insert(record.name).second) {
      error = "tool catalog baseline duplicate tool: " + record.name;
      return false;
    }
  }
  if (baseline.tools.size() + 4 != baseline.expected_catalog_total) {
    error = "tool catalog baseline tool records do not match catalog_total";
    return false;
  }
  return true;
}

bool is_high_risk_side_effect(const std::string &side_effect) {
  return side_effect == "Destructive" || side_effect == "CodeExecute" ||
         side_effect == "Process" || side_effect == "GameRuntime";
}

bool matches_tool_record(const ToolCatalogRecord &record, const std::string &name,
                         const std::string &category, bool mutating,
                         bool has_schema_params, int param_count) {
  if (record.name != name || record.category != category) return false;
  if (mutating != (record.side_effect != "None")) return false;
  if (has_schema_params != (record.param_count > 0 || record.has_action_schema)) return false;
  if (record.param_count >= 0 && (param_count > 0) != (record.param_count > 0)) return false;
  return true;
}
} // namespace gda_test
