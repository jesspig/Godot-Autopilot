#include "app/commands/helpers.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include "model/json_parse.hpp"
#include "platform/platform.hpp"
#include "services/gcp/request.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

int seconds_to_millis(const std::string& text, int fallback_millis) {
  if (text.empty()) return fallback_millis;
  char* end = nullptr;
  const double seconds = std::strtod(text.c_str(), &end);
  if (end == nullptr || *end != '\0') return fallback_millis;
  if (!(seconds > 0.0)) return fallback_millis;
  return static_cast<int>(seconds * 1000.0);
}

}  // namespace

target::TargetSelector selector_from(const spec::OptionsView& options) {
  target::TargetSelector selector;
  options.option_text("id", selector.id);
  options.option_text("project", selector.project);
  options.option_text("socketText", selector.socket_text);
  return selector;
}

int request_timeout_millis(const spec::OptionsView& options) {
  std::string text;
  options.option_text("timeoutText", text);
  return seconds_to_millis(text, 30000);
}

int auth_timeout_millis(const spec::OptionsView& options) {
  std::string text;
  options.option_text("authTimeoutText", text);
  return seconds_to_millis(text, 1000);
}

std::string native_identity(const target::ResolvedTarget& target) {
  if (!target.instance_id.empty()) return target.instance_id;
  if (target.has_record) return target.record.instance_id;
  return std::string();
}

bool is_protocol_tool(std::string_view name) {
  return name == "ping" || name == "search_tools" || name == "list_categories" || name == "get_tool_detail";
}

std::string tool_risk(std::string_view tool) {
  static const std::string_view kHigh[] = {"code_execute", "delete_scene_node", "execute_script",
                                           "game_scene_control", "game_stop", "os_process", "shell_run"};
  static const std::string_view kLow[] = {"get_debugger_scene_tree", "get_editor_state", "game_state",
                                          "get_tool_detail", "list_categories", "ping", "physics_query",
                                          "search_tools", "system_status"};
  static const std::string_view kPrefixes[] = {"audio_",  "cache_", "debug_", "editor_", "game_",
                                               "install_", "job_",  "monitor_", "os_",    "project_",
                                               "resource_", "scene_", "script_", "tilemap_", "trace_",
                                               "update_"};
  for (const std::string_view name : kHigh) {
    if (tool == name) return "high";
  }
  for (const std::string_view name : kLow) {
    if (tool == name) return "none";
  }
  for (const std::string_view prefix : kPrefixes) {
    if (tool.size() >= prefix.size() && tool.compare(0, prefix.size(), prefix) == 0) return "high";
  }
  return "none";
}

model::JsonValue string_array(const std::vector<std::string>& values) {
  model::JsonValue array = model::JsonValue::array();
  for (const std::string& value : values) array.push(model::JsonValue::string(value));
  return array;
}

std::vector<std::string> split_tags(std::string_view text) {
  std::vector<std::string> tags;
  std::string current;
  for (const char ch : text) {
    if (ch != ',') {
      current.push_back(ch);
      continue;
    }
    std::size_t begin = 0;
    std::size_t end = current.size();
    while (begin < end && (current[begin] == ' ' || current[begin] == '\t')) ++begin;
    while (end > begin && (current[end - 1] == ' ' || current[end - 1] == '\t')) --end;
    if (end > begin) tags.push_back(current.substr(begin, end - begin));
    current.clear();
  }
  std::size_t begin = 0;
  std::size_t end = current.size();
  while (begin < end && (current[begin] == ' ' || current[begin] == '\t')) ++begin;
  while (end > begin && (current[end - 1] == ' ' || current[end - 1] == '\t')) --end;
  if (end > begin) tags.push_back(current.substr(begin, end - begin));
  return tags;
}

std::string lower_text(std::string_view text) {
  std::string out(text);
  for (char& ch : out) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return out;
}

double round_digits(double value, int digits) {
  const double factor = std::pow(10.0, digits);
  return std::round(value * factor) / factor;
}

double percentile_value(const std::vector<double>& sorted, double ratio) {
  if (sorted.empty()) return 0.0;
  double index = std::ceil(static_cast<double>(sorted.size()) * ratio) - 1.0;
  if (index < 0.0) index = 0.0;
  const double maximum = static_cast<double>(sorted.size() - 1);
  if (index > maximum) index = maximum;
  return sorted[static_cast<std::size_t>(index)];
}

bool matches_verb(const std::string& name, const std::vector<std::string>& verbs) {
  for (const std::string& verb : verbs) {
    if (name.rfind(verb + "_", 0) == 0) return true;
    const std::string marker = "_" + verb + "_";
    if (name.find(marker) != std::string::npos) return true;
  }
  return false;
}

bool is_write_tool(const std::string& name) {
  return matches_verb(name, {"set", "write", "create", "add", "save", "delete", "remove", "move", "rename",
                             "attach", "connect", "apply", "load", "run", "execute", "start", "stop", "clear",
                             "erase", "import", "export"});
}

bool is_read_tool(const std::string& name) {
  return matches_verb(name, {"get", "list", "read", "search", "find", "describe", "inspect", "status", "tree",
                             "query", "show", "count"});
}

model::JsonValue top_entries(const std::map<std::string, double>& counts) {
  std::vector<std::pair<std::string, double>> entries(counts.begin(), counts.end());
  std::sort(entries.begin(), entries.end(),
            [](const std::pair<std::string, double>& left, const std::pair<std::string, double>& right) {
              if (left.second != right.second) return left.second > right.second;
              return left.first < right.first;
            });
  model::JsonValue array = model::JsonValue::array();
  const std::size_t limit = entries.size() < 10 ? entries.size() : 10;
  for (std::size_t index = 0; index < limit; ++index) {
    model::JsonValue entry = model::JsonValue::object();
    entry.set("name", model::JsonValue::string(entries[index].first));
    entry.set("count", model::JsonValue::number(entries[index].second));
    array.push(std::move(entry));
  }
  return array;
}

std::vector<services::gcp::RequestParam> encode_json_object_params(const model::JsonValue& args) {
  std::vector<services::gcp::RequestParam> params;
  for (const model::JsonValue::Member& member : args.members()) {
    services::gcp::RequestParam param;
    param.key = member.first;
    if (member.second.is_string()) {
      param.value = member.second.as_string();
    } else {
      param.value = member.second.dump_compact();
    }
    params.push_back(param);
  }
  return params;
}

std::vector<std::string> list_jsonl_files(const std::string& directory) {
  std::vector<std::string> files;
  std::string error;
  std::vector<std::string> entries;
  if (!gda::cli::platform::fs_list_directory(directory, entries, error)) return files;
  const std::string suffix = ".jsonl";
  for (const std::string& entry : entries) {
    if (entry.size() < suffix.size()) continue;
    if (entry.compare(entry.size() - suffix.size(), suffix.size(), suffix) != 0) continue;
    files.push_back(gda::cli::platform::path_join(directory, entry));
  }
  return files;
}

void for_each_jsonl_object(const std::string& file,
                           const std::function<void(const model::JsonValue&)>& visit) {
  std::string text;
  std::string error;
  if (!gda::cli::platform::fs_read_file(file, text, error)) return;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t end = text.find('\n', start);
    std::string line = end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty()) {
      model::JsonValue parsed;
      std::string parse_error;
      if (model::parse_json(line, parsed, parse_error) && parsed.is_object()) visit(parsed);
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
}

}  // namespace app
}  // namespace cli
}  // namespace gda
