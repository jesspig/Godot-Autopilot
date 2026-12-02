#include "core/transport/ipc_endpoint.hpp"

#include <random>

#include "core/storage/project_store.hpp"

namespace godot_autopilot {
namespace ipc_endpoint {

namespace {

std::string join_path(const std::string &dir, const std::string &name) {
  if (dir.empty()) {
    return name;
  }
  const char last = dir.back();
  if (last == '/' || last == '\\') {
    return dir + name;
  }
#ifdef _WIN32
  return dir + "\\" + name;
#else
  return dir + "/" + name;
#endif
}

std::string hash_key(const std::string &project_path) {
  return ProjectStore::project_path_hash(project_path);
}

std::string suffix_text(const std::string &random_suffix) {
  std::string text;
  for (const char ch : random_suffix) {
    if ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
        (ch >= 'A' && ch <= 'F')) {
      text.push_back(ch);
      if (text.size() == kSocketSuffixChars) {
        break;
      }
    }
  }
  if (text.empty()) {
    text = "00000000";
  }
  return text;
}

std::string socket_file_name(const std::string &project_name,
                             const std::string &project_path, int pid,
                             const std::string &random_suffix,
                             bool include_project) {
  const std::string sanitized = ProjectStore::sanitize_project_name(project_name);
  const std::string base = sanitized.empty() ? std::string("project") : sanitized;
  const std::string identity =
      std::to_string(pid) + "-" + suffix_text(random_suffix);
  if (include_project) {
    return base + "-" + hash_key(project_path) + "-" + identity + ".sock";
  }
  return hash_key(project_path) + "-" + identity + ".sock";
}

} // namespace

std::string generate_socket_suffix() {
  static const char kHex[] = "0123456789abcdef";
  std::random_device device;
  std::uniform_int_distribution<std::size_t> distribution(
      0, sizeof(kHex) - 2);
  std::string suffix;
  suffix.reserve(kSocketSuffixChars);
  for (std::size_t i = 0; i < kSocketSuffixChars; ++i) {
    suffix.push_back(kHex[distribution(device)]);
  }
  return suffix;
}

std::string derive_socket_path(const std::string &project_name,
                               const std::string &project_path,
                               const std::string &run_dir,
                               const std::string &fallback_dir, int pid,
                               const std::string &random_suffix) {
  const std::string candidate = join_path(
      run_dir,
      socket_file_name(project_name, project_path, pid, random_suffix, true));
  if (candidate.size() <= kMaxSocketPathChars) {
    return candidate;
  }
  return join_path(
      fallback_dir,
      socket_file_name(project_name, project_path, pid, random_suffix, false));
}

} // namespace ipc_endpoint
} // namespace godot_autopilot