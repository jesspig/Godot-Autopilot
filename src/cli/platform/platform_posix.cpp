#include "platform/platform.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <string_view>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace gda {
namespace cli {
namespace platform {
namespace {

volatile sig_atomic_t g_interrupted = 0;

void interrupt_handler(int) { g_interrupted = 1; }

bool is_separator(char ch) { return ch == '/'; }

}  // namespace

char path_separator() { return '/'; }

bool path_is_absolute(std::string_view path) { return !path.empty() && path[0] == '/'; }

std::string path_join(std::string_view left, std::string_view right) {
  if (right.empty()) return std::string(left);
  if (path_is_absolute(right)) return std::string(right);
  if (left.empty()) return std::string(right);
  std::string result(left);
  while (result.size() > 1 && is_separator(result.back())) result.pop_back();
  result += '/';
  result.append(right);
  return result;
}

std::string path_normalize(std::string_view path) {
  if (path.empty()) return std::string(".");
  const bool absolute = path[0] == '/';
  std::vector<std::string> parts;
  std::size_t start = 0;
  while (start <= path.size()) {
    const std::size_t end = path.find('/', start);
    const std::string segment =
        end == std::string_view::npos ? std::string(path.substr(start)) : std::string(path.substr(start, end - start));
    if (segment == "..") {
      if (!parts.empty()) parts.pop_back();
    } else if (!segment.empty() && segment != ".") {
      parts.push_back(segment);
    }
    if (end == std::string_view::npos) break;
    start = end + 1;
  }
  std::string result;
  if (absolute) result += '/';
  for (std::size_t index = 0; index < parts.size(); ++index) {
    if (index > 0) result += '/';
    result += parts[index];
  }
  if (result.empty()) return std::string(".");
  return result;
}

std::string path_key(std::string_view path) { return path_normalize(path); }

std::string path_parent(std::string_view path) {
  const std::string text = path_normalize(path);
  const std::size_t position = text.find_last_of('/');
  if (position == std::string::npos) return std::string(".");
  if (position == 0) return std::string("/");
  return text.substr(0, position);
}

std::string path_filename(std::string_view path) {
  const std::string text = path_normalize(path);
  const std::size_t position = text.find_last_of('/');
  return position == std::string::npos ? text : text.substr(position + 1);
}

std::string path_extension(std::string_view path) {
  const std::string name = path_filename(path);
  const std::size_t position = name.find_last_of('.');
  if (position == std::string::npos || position == 0) return std::string();
  return name.substr(position);
}

bool fs_exists(std::string_view path) {
  const std::string narrow(path);
  struct stat info;
  return ::stat(narrow.c_str(), &info) == 0;
}

bool fs_is_directory(std::string_view path) {
  const std::string narrow(path);
  struct stat info;
  if (::stat(narrow.c_str(), &info) != 0) return false;
  return S_ISDIR(info.st_mode);
}

bool fs_read_file(std::string_view path, std::string& out, std::string& error) {
  out.clear();
  error.clear();
  const std::string narrow(path);
  const int handle = ::open(narrow.c_str(), O_RDONLY);
  if (handle < 0) {
    error = std::strerror(errno);
    return false;
  }
  char buffer[65536];
  while (true) {
    const ssize_t read = ::read(handle, buffer, sizeof(buffer));
    if (read < 0) {
      if (errno == EINTR) continue;
      error = std::strerror(errno);
      ::close(handle);
      return false;
    }
    if (read == 0) break;
    out.append(buffer, static_cast<std::size_t>(read));
  }
  ::close(handle);
  return true;
}

bool fs_write_file(std::string_view path, std::string_view bytes, std::string& error) {
  error.clear();
  const std::string narrow(path);
  const int handle = ::open(narrow.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (handle < 0) {
    error = std::strerror(errno);
    return false;
  }
  std::size_t written_total = 0;
  while (written_total < bytes.size()) {
    const ssize_t written = ::write(handle, bytes.data() + written_total, bytes.size() - written_total);
    if (written < 0) {
      if (errno == EINTR) continue;
      error = std::strerror(errno);
      ::close(handle);
      return false;
    }
    written_total += static_cast<std::size_t>(written);
  }
  ::close(handle);
  return true;
}

bool fs_make_directories(std::string_view path, std::string& error) {
  error.clear();
  const std::string normalized = path_normalize(path);
  if (normalized == "." || normalized == "/") return true;
  std::size_t cursor = 1;
  while (cursor <= normalized.size()) {
    const std::size_t separator = normalized.find('/', cursor);
    const std::string current = separator == std::string::npos ? normalized : normalized.substr(0, separator);
    if (!current.empty() && !fs_is_directory(current)) {
      if (::mkdir(current.c_str(), 0755) != 0 && errno != EEXIST) {
        error = std::strerror(errno);
        return false;
      }
    }
    if (separator == std::string::npos) break;
    cursor = separator + 1;
  }
  return true;
}

bool fs_remove_file(std::string_view path, std::string& error) {
  error.clear();
  const std::string narrow(path);
  if (::unlink(narrow.c_str()) != 0 && errno != ENOENT) {
    error = std::strerror(errno);
    return false;
  }
  return true;
}

bool fs_remove_tree(std::string_view path, std::string& error) {
  error.clear();
  if (!fs_exists(path)) return true;
  if (!fs_is_directory(path)) return fs_remove_file(path, error);
  std::vector<std::string> entries;
  if (!fs_list_directory(path, entries, error)) return false;
  for (const std::string& entry : entries) {
    const std::string child = path_join(path, entry);
    if (fs_is_directory(child)) {
      if (!fs_remove_tree(child, error)) return false;
    } else {
      if (!fs_remove_file(child, error)) return false;
    }
  }
  const std::string narrow(path);
  if (::rmdir(narrow.c_str()) != 0 && errno != ENOENT) {
    error = std::strerror(errno);
    return false;
  }
  return true;
}

bool fs_make_executable(std::string_view path, std::string& error) {
  error.clear();
  if (chmod(std::string(path).c_str(), 0755) != 0) {
    error = std::strerror(errno);
    return false;
  }
  return true;
}

bool fs_rename(std::string_view from, std::string_view to, std::string& error) {
  error.clear();
  const std::string source(from);
  const std::string target(to);
  if (::rename(source.c_str(), target.c_str()) != 0) {
    error = std::strerror(errno);
    return false;
  }
  return true;
}

bool fs_list_directory(std::string_view path, std::vector<std::string>& out, std::string& error) {
  out.clear();
  error.clear();
  const std::string narrow(path);
  DIR* handle = ::opendir(narrow.c_str());
  if (handle == nullptr) {
    if (errno == ENOENT) return true;
    error = std::strerror(errno);
    return false;
  }
  while (struct dirent* entry = ::readdir(handle)) {
    const std::string name(entry->d_name);
    if (name == "." || name == "..") continue;
    out.push_back(name);
  }
  ::closedir(handle);
  std::sort(out.begin(), out.end());
  return true;
}

bool fs_current_directory(std::string& out, std::string& error) {
  error.clear();
  char buffer[4096];
  if (::getcwd(buffer, sizeof(buffer)) == nullptr) {
    error = std::strerror(errno);
    return false;
  }
  out = std::string(buffer);
  return true;
}

FileCreateResult fs_create_exclusive(std::string_view path, std::string_view bytes, std::string& error) {
  error.clear();
  const std::string target(path);
  const int fd = open(target.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0644);
  if (fd < 0) {
    if (errno == EEXIST) return FileCreateResult::Exists;
    error = std::strerror(errno);
    return FileCreateResult::Failed;
  }
  std::size_t written_total = 0;
  while (written_total < bytes.size()) {
    const ssize_t written = write(fd, bytes.data() + written_total, bytes.size() - written_total);
    if (written < 0) {
      if (errno == EINTR) continue;
      error = std::strerror(errno);
      close(fd);
      return FileCreateResult::Failed;
    }
    written_total += static_cast<std::size_t>(written);
  }
  close(fd);
  return FileCreateResult::Created;
}

bool fs_file_mtime_millis(std::string_view path, std::int64_t& epoch_millis) {
  epoch_millis = 0;
  struct stat information {};
  if (stat(std::string(path).c_str(), &information) != 0) return false;
#if defined(__APPLE__)
  epoch_millis = static_cast<std::int64_t>(information.st_mtimespec.tv_sec) * 1000 +
                 static_cast<std::int64_t>(information.st_mtimespec.tv_nsec) / 1000000;
#else
  epoch_millis = static_cast<std::int64_t>(information.st_mtim.tv_sec) * 1000 +
                 static_cast<std::int64_t>(information.st_mtim.tv_nsec) / 1000000;
#endif
  return true;
}

bool fs_replace_file(std::string_view from, std::string_view to, std::string& error) {
  error.clear();
  if (rename(std::string(from).c_str(), std::string(to).c_str()) != 0) {
    error = std::strerror(errno);
    return false;
  }
  return true;
}

bool fs_replace_file_with_backup(std::string_view from, std::string_view to, std::string_view backup,
                                 std::string& error) {
  error.clear();
  const std::string target(to);
  if (fs_exists(target)) {
    const std::string backup_path(backup);
    std::string remove_error;
    fs_remove_file(backup_path, remove_error);
    if (link(target.c_str(), backup_path.c_str()) != 0) {
      error = std::strerror(errno);
      return false;
    }
  }
  return fs_replace_file(from, to, error);
}

std::string path_absolute(std::string_view path) {
  if (path_is_absolute(path)) return path_normalize(path);
  std::string current;
  std::string error;
  if (!fs_current_directory(current, error)) return path_normalize(path);
  return path_normalize(path_join(current, path));
}

bool env_get(std::string_view name, std::string& out) {
  const std::string narrow(name);
  const char* value = std::getenv(narrow.c_str());
  if (value == nullptr) {
    out.clear();
    return false;
  }
  out = std::string(value);
  return true;
}

bool env_get_non_empty(std::string_view name, std::string& out) {
  return env_get(name, out) && !out.empty();
}

bool env_set(std::string_view name, std::string_view value) {
  const std::string narrow_name(name);
  const std::string narrow_value(value);
  return ::setenv(narrow_name.c_str(), narrow_value.c_str(), 1) == 0;
}

std::string env_home_directory() {
  std::string value;
  if (env_get_non_empty("HOME", value)) return value;
  return std::string();
}

std::string env_app_data_directory() {
  std::string value;
  if (env_get_non_empty("XDG_CONFIG_HOME", value)) return value;
  const std::string home = env_home_directory();
  return home.empty() ? home : path_join(home, ".config");
}

std::string env_temp_directory() {
  std::string value;
  if (env_get_non_empty("TMPDIR", value)) return value;
  return std::string("/tmp");
}

std::vector<std::string> command_line_arguments(int argc, char** argv) {
  std::vector<std::string> result;
  result.reserve(static_cast<std::size_t>(argc > 0 ? argc : 0));
  for (int index = 0; index < argc; ++index) {
    if (argv[index] != nullptr) result.push_back(std::string(argv[index]));
  }
  return result;
}

void install_interrupt_handler() {
  struct sigaction action;
  std::memset(&action, 0, sizeof(action));
  action.sa_handler = interrupt_handler;
  sigemptyset(&action.sa_mask);
  action.sa_flags = 0;
  ::sigaction(SIGINT, &action, nullptr);
  ::sigaction(SIGTERM, &action, nullptr);
  ::signal(SIGPIPE, SIG_IGN);
}

void request_interrupt() { g_interrupted = 1; }

bool interrupted() { return g_interrupted != 0; }

void clear_interrupted() { g_interrupted = 0; }

int interrupt_exit_code() { return 130; }

void sleep_millis(std::int64_t millis) {
  if (millis <= 0) return;
  timespec request{};
  request.tv_sec = static_cast<time_t>(millis / 1000);
  request.tv_nsec = static_cast<long>((millis % 1000) * 1000000);
  while (nanosleep(&request, &request) != 0 && errno == EINTR) {
  }
}

bool write_stdout(std::string_view bytes) {
  if (bytes.empty()) return true;
  const std::size_t written = std::fwrite(bytes.data(), 1, bytes.size(), stdout);
  return std::fflush(stdout) == 0 && written == bytes.size();
}

bool write_stderr(std::string_view bytes) {
  if (bytes.empty()) return true;
  const std::size_t written = std::fwrite(bytes.data(), 1, bytes.size(), stderr);
  return std::fflush(stderr) == 0 && written == bytes.size();
}

bool read_stdin_all(std::string& out, std::string& error) {
  out.clear();
  error.clear();
  char buffer[8192];
  for (;;) {
    const std::size_t received = std::fread(buffer, 1, sizeof(buffer), stdin);
    out.append(buffer, received);
    if (received < sizeof(buffer)) {
      if (std::ferror(stdin) != 0) {
        error = "cannot read standard input";
        return false;
      }
      break;
    }
  }
  return true;
}

}  // namespace platform
}  // namespace cli
}  // namespace gda
