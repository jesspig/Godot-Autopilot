#include "services/docs/engine.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <vector>

#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/store/registry.hpp"

namespace gda {
namespace cli {
namespace services {
namespace docs {
namespace {

constexpr int kVersionTimeoutMillis = 30000;

std::string read_all(const std::string& path) {
  std::string text;
  std::string error;
  gda::cli::platform::fs_read_file(path, text, error);
  return text;
}

struct RunResult {
  bool completed = false;
  int exit_code = -1;
  std::string stdout_text;
  std::string stderr_text;
};

RunResult run_capture(const std::string& binary, const std::vector<std::string>& arguments,
                      const std::string& working_directory, int timeout_millis) {
  RunResult result;
  const std::string stamp =
      std::to_string(gda::cli::platform::process_current_pid()) + "-" +
      std::to_string(gda::cli::platform::clock_now_millis());
  std::vector<std::string> directories;
  std::string cwd;
  std::string cwd_error;
  if (gda::cli::platform::fs_current_directory(cwd, cwd_error)) directories.push_back(cwd);
  const std::string temp = gda::cli::platform::env_temp_directory();
  if (!temp.empty()) directories.push_back(temp);
  std::string base;
  for (const std::string& directory : directories) {
    std::string probe_error;
    const std::string candidate = gda::cli::platform::path_join(directory, "gda-docs-" + stamp);
    if (gda::cli::platform::fs_make_directories(directory, probe_error) &&
        gda::cli::platform::fs_write_file(candidate + ".probe", "", probe_error)) {
      gda::cli::platform::fs_remove_file(candidate + ".probe", probe_error);
      base = candidate;
      break;
    }
  }
  if (base.empty()) {
    result.stderr_text = "no writable scratch directory for the Godot process";
    return result;
  }
  const std::string out_path = base + ".out";
  const std::string log_path = base + ".log";
  gda::cli::platform::ProcessLaunch launch;
  launch.executable = binary;
  launch.arguments = arguments;
  launch.working_directory = working_directory;
  launch.log_path = log_path;
  const gda::cli::platform::ProcessStart started = gda::cli::platform::process_launch(launch);
  if (!started.started) {
    result.stderr_text = started.error;
    return result;
  }
  int exit_code = -1;
  if (!gda::cli::platform::process_wait_for(started.pid, timeout_millis, exit_code)) {
    gda::cli::platform::process_terminate(started.pid, false);
    result.stderr_text = "timed out";
    return result;
  }
  result.completed = true;
  result.exit_code = exit_code;
  result.stdout_text = read_all(log_path);
  std::string ignored;
  gda::cli::platform::fs_remove_file(log_path, ignored);
  gda::cli::platform::fs_remove_file(out_path, ignored);
  return result;
}

bool parse_version_line(const std::string& line, ApiHeader& version) {
  std::size_t index = 0;
  const auto read_number = [&line, &index]() -> int {
    int value = 0;
    while (index < line.size() && line[index] >= '0' && line[index] <= '9') {
      value = value * 10 + (line[index] - '0');
      ++index;
    }
    return value;
  };
  if (index >= line.size() || !std::isdigit(static_cast<unsigned char>(line[index]))) return false;
  version = ApiHeader();
  version.major = read_number();
  if (index >= line.size() || line[index] != '.') return false;
  ++index;
  version.minor = read_number();
  if (index < line.size() && line[index] == '.') {
    const std::size_t save = index;
    ++index;
    if (index < line.size() && std::isdigit(static_cast<unsigned char>(line[index]))) {
      version.patch = read_number();
    } else {
      index = save;
    }
  }
  if (index < line.size() && line[index] == '.') {
    ++index;
    std::string status;
    while (index < line.size()) {
      const char ch = line[index];
      const bool allowed = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
                           ch == '_' || ch == '-';
      if (!allowed) break;
      status.push_back(ch);
      ++index;
    }
    if (!status.empty()) version.status = status;
  }
  version.full_name = line;
  version.has_full_name = true;
  return true;
}

std::string first_non_empty_line(const std::string& text) {
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t end = text.find('\n', start);
    std::string line = end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::size_t begin = 0;
    while (begin < line.size() && (line[begin] == ' ' || line[begin] == '\t')) ++begin;
    std::size_t finish = line.size();
    while (finish > begin && (line[finish - 1] == ' ' || line[finish - 1] == '\t')) --finish;
    if (finish > begin) return line.substr(begin, finish - begin);
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return std::string();
}

std::string search_path_godot() {
  std::string path_text;
  if (!gda::cli::platform::env_get_non_empty("PATH", path_text)) return std::string();
  const char separator = gda::cli::platform::path_separator() == '\\' ? ';' : ':';
  const std::vector<std::string> names = gda::cli::platform::path_separator() == '\\'
                                             ? std::vector<std::string>{"godot.exe", "godot4.exe"}
                                             : std::vector<std::string>{"godot", "godot4"};
  std::size_t start = 0;
  while (start <= path_text.size()) {
    const std::size_t end = path_text.find(separator, start);
    const std::string directory =
        end == std::string::npos ? path_text.substr(start) : path_text.substr(start, end - start);
    if (!directory.empty()) {
      for (const std::string& name : names) {
        const std::string candidate = gda::cli::platform::path_join(directory, name);
        if (gda::cli::platform::fs_exists(candidate) && !gda::cli::platform::fs_is_directory(candidate)) {
          return candidate;
        }
      }
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return std::string();
}

bool read_project_pin_impl(const std::string& project, ApiHeader& out) {
  std::string directory = gda::cli::platform::path_absolute(project);
  for (int level = 0; level < 64; ++level) {
    const std::string candidate = gda::cli::platform::path_join(directory, "project.godot");
    std::string text;
    std::string error;
    if (gda::cli::platform::fs_read_file(candidate, text, error)) {
      const std::string marker = "config/features=PackedStringArray(";
      const std::size_t position = text.find(marker);
      if (position == std::string::npos) return false;
      const std::size_t close = text.find(')', position);
      if (close == std::string::npos) return false;
      const std::string body = text.substr(position + marker.size(), close - position - marker.size());
      for (std::size_t index = 0; index + 1 < body.size(); ++index) {
        if (body[index] != '"') continue;
        const std::size_t end = body.find('"', index + 1);
        if (end == std::string::npos) break;
        const std::string item = body.substr(index + 1, end - index - 1);
        const std::size_t dot = item.find('.');
        if (dot == std::string::npos) {
          index = end;
          continue;
        }
        const std::string major = item.substr(0, dot);
        const std::string minor = item.substr(dot + 1);
        const bool digits = !major.empty() && !minor.empty() &&
                            major.find_first_not_of("0123456789") == std::string::npos &&
                            minor.find_first_not_of("0123456789") == std::string::npos;
        if (!digits) {
          index = end;
          continue;
        }
        out = ApiHeader();
        out.major = std::atoi(major.c_str());
        out.minor = std::atoi(minor.c_str());
        return true;
      }
      return false;
    }
    const std::string parent = gda::cli::platform::path_parent(directory);
    if (parent == directory) break;
    directory = parent;
  }
  return false;
}

}  // namespace

bool read_project_pin(const std::string& project, ApiHeader& out) {
  return read_project_pin_impl(project, out);
}

bool read_godot_version(const std::string& binary, ApiHeader& version, std::string& error) {
  error.clear();
  const RunResult result = run_capture(binary, {"--version"}, std::string(), kVersionTimeoutMillis);
  if (!result.completed || result.exit_code != 0) {
    const std::string detail = result.completed ? std::string() : result.stderr_text;
    error = "cannot read the Godot version from " + binary + (detail.empty() ? "" : ": " + detail);
    return false;
  }
  const std::string line = first_non_empty_line(result.stdout_text);
  if (!parse_version_line(line, version)) {
    error = "cannot parse the Godot version reported by " + binary + ": " + line;
    return false;
  }
  return true;
}

bool resolve_engine(std::string_view explicit_godot, const std::string& project, const std::string& plugin_root,
                    EngineResolution& out, std::string& error) {
  error.clear();
  if (!explicit_godot.empty()) {
    out.binary = gda::cli::platform::path_absolute(std::string(explicit_godot));
    out.source = "explicit";
    if (!read_godot_version(out.binary, out.version, error)) return false;
    out.key = bucket_key(out.version.major, out.version.minor, out.version.status);
    return true;
  }
  store::RegistryData registry;
  std::string registry_error;
  if (store::registry_load(gda::cli::platform::path_join(plugin_root, "cli"), registry, registry_error) ==
      store::RegistryStatus::kOk) {
    const std::string key = store::registry_project_key(project);
    for (const store::RegistryEntry& entry : registry.instances) {
      if (entry.godot.empty()) continue;
      if (entry.project.empty() || store::registry_project_key(entry.project) != key) continue;
      ApiHeader version;
      std::string version_error;
      if (!read_godot_version(entry.godot, version, version_error)) continue;
      out.binary = entry.godot;
      out.source = "live";
      out.version = version;
      out.key = bucket_key(version.major, version.minor, version.status);
      return true;
    }
  }
  ApiHeader pin;
  if (read_project_pin_impl(project, pin)) {
    out.key = bucket_key(pin.major, pin.minor, pin.status);
    out.source = "project";
    out.binary.clear();
    out.version = pin;
    return true;
  }
  const std::vector<DocsBucketSummary> buckets = list_docs_buckets(plugin_root);
  if (!buckets.empty()) {
    const DocsBucketSummary& newest = buckets.back();
    out.key = newest.key;
    out.source = "newest-cache";
    out.binary = newest.meta.source_binary;
    out.version.major = newest.meta.engine.major;
    out.version.minor = newest.meta.engine.minor;
    out.version.patch = newest.meta.engine.patch;
    out.version.status = newest.meta.engine.status;
    out.version.full_name = newest.meta.engine.full_name;
    out.version.has_full_name = !newest.meta.engine.full_name.empty();
    return true;
  }
  const std::string binary = search_path_godot();
  if (binary.empty()) {
    error = "cannot locate the Godot executable (pass --godot or put godot on PATH)";
    return false;
  }
  out.binary = binary;
  out.source = "path";
  if (!read_godot_version(binary, out.version, error)) return false;
  out.key = bucket_key(out.version.major, out.version.minor, out.version.status);
  return true;
}

bool export_docs(const std::string& binary, const std::string& project, int timeout_millis, std::string& text,
                 std::string& error) {
  text.clear();
  error.clear();
  const RunResult result = run_capture(binary, {"--headless", "--dump-extension-api-with-docs"}, project,
                                       timeout_millis);
  if (!result.completed) {
    error = "the Godot docs export did not finish: " + result.stderr_text;
    return false;
  }
  if (result.exit_code != 0) {
    std::string detail;
    const std::string trimmed = result.stdout_text;
    std::size_t start = 0;
    std::vector<std::string> lines;
    while (start <= trimmed.size()) {
      const std::size_t end = trimmed.find('\n', start);
      std::string line = end == std::string::npos ? trimmed.substr(start) : trimmed.substr(start, end - start);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (!line.empty()) lines.push_back(line);
      if (end == std::string::npos) break;
      start = end + 1;
    }
    const std::size_t take = lines.size() < 3 ? lines.size() : 3;
    for (std::size_t index = lines.size() - take; index < lines.size(); ++index) {
      if (!detail.empty()) detail += " ";
      detail += lines[index];
    }
    error = "the Godot docs export failed (exit " + std::to_string(result.exit_code) + ")" +
            (detail.empty() ? "" : ": " + detail);
    return false;
  }
  text = result.stdout_text;
  if (text.find_first_not_of(" \t\r\n") == std::string::npos) {
    error = "the Godot docs export produced no output";
    return false;
  }
  return true;
}

bool load_docs_index(const std::string& plugin_root, std::string_view key, ApiIndex& out, std::string& error,
                     std::string* raw_text) {
  DocsBucket bucket;
  if (!read_docs_bucket(plugin_root, key, bucket)) {
    error = "no cached docs for engine " + std::string(key) + " (run 'gda docs sync')";
    return false;
  }
  if (raw_text != nullptr) *raw_text = bucket.text;
  return parse_dump(bucket.text, out, error);
}

bool load_external_docs(const std::string& path, ApiIndex& out, std::string& error) {
  std::string text;
  std::string read_error;
  if (!gda::cli::platform::fs_read_file(gda::cli::platform::path_absolute(path), text, read_error)) {
    error = "cannot read --docs-file: " + path;
    return false;
  }
  return parse_dump(text, out, error);
}

}  // namespace docs
}  // namespace services
}  // namespace cli
}  // namespace gda
