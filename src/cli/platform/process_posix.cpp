#include "platform/process.hpp"

#include "platform/platform.hpp"

#include <cerrno>
#include <climits>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <libproc.h>
#include <mach-o/dyld.h>
#include <sys/proc.h>
#include <sys/proc_info.h>
#include <sys/sysctl.h>
#endif

extern char** environ;

namespace gda {
namespace cli {
namespace platform {
namespace {

void close_fd(int fd) {
  if (fd >= 0) close(fd);
}

bool set_close_on_exec(int fd) { return fcntl(fd, F_SETFD, FD_CLOEXEC) == 0; }

std::string resolve_executable(std::string_view executable) {
  if (executable.empty()) return std::string();
  if (executable.find('/') != std::string_view::npos) return std::string(executable);
  std::string search_path;
  if (!env_get_non_empty("PATH", search_path)) return std::string(executable);
  std::size_t start = 0;
  while (start <= search_path.size()) {
    const std::size_t end = search_path.find(':', start);
    const std::string directory =
        end == std::string::npos ? search_path.substr(start) : search_path.substr(start, end - start);
    if (!directory.empty()) {
      const std::string candidate = path_join(directory, executable);
      struct stat information {};
      if (stat(candidate.c_str(), &information) == 0 && S_ISREG(information.st_mode) &&
          access(candidate.c_str(), X_OK) == 0) {
        return candidate;
      }
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return std::string(executable);
}

std::vector<std::string> build_environment(const std::vector<std::pair<std::string, std::string>>& overrides) {
  std::vector<std::string> entries;
  for (char** cursor = environ; cursor != nullptr && *cursor != nullptr; ++cursor) {
    entries.push_back(std::string(*cursor));
  }
  for (const std::pair<std::string, std::string>& item : overrides) {
    const std::string prefix = item.first + "=";
    bool replaced = false;
    for (std::string& entry : entries) {
      if (entry.compare(0, prefix.size(), prefix) == 0) {
        entry = prefix + item.second;
        replaced = true;
      }
    }
    if (!replaced) entries.push_back(prefix + item.second);
  }
  return entries;
}

bool read_start_time_from_proc(pid_t pid, std::int64_t& epoch_millis) {
#if defined(__APPLE__)
  struct proc_bsdinfo information {};
  const int length = proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &information, sizeof(information));
  if (length != static_cast<int>(sizeof(information))) return false;
  epoch_millis = static_cast<std::int64_t>(information.pbi_start_tvsec) * 1000 +
                 static_cast<std::int64_t>(information.pbi_start_tvusec) / 1000;
  return true;
#else
  std::string stat_text;
  std::string error;
  if (!fs_read_file("/proc/" + std::to_string(pid) + "/stat", stat_text, error)) return false;
  const std::size_t close = stat_text.rfind(')');
  if (close == std::string::npos || close + 2 >= stat_text.size()) return false;
  std::vector<std::string> fields;
  std::size_t start = close + 2;
  while (start <= stat_text.size()) {
    const std::size_t end = stat_text.find(' ', start);
    fields.push_back(end == std::string::npos ? stat_text.substr(start) : stat_text.substr(start, end - start));
    if (end == std::string::npos) break;
    start = end + 1;
  }
  if (fields.size() <= 19) return false;
  const std::int64_t ticks = std::strtoll(fields[19].c_str(), nullptr, 10);
  std::string boot_text;
  if (!fs_read_file("/proc/stat", boot_text, error)) return false;
  std::int64_t boot_seconds = 0;
  const std::size_t boot_position = boot_text.find("btime ");
  if (boot_position == std::string::npos) return false;
  boot_seconds = std::strtoll(boot_text.c_str() + boot_position + 6, nullptr, 10);
  const long ticks_per_second = sysconf(_SC_CLK_TCK);
  if (ticks_per_second <= 0) return false;
  epoch_millis = boot_seconds * 1000 + ticks * 1000 / ticks_per_second;
  return true;
#endif
}

bool process_is_zombie(pid_t pid) {
  int probe_status = 0;
  const pid_t probe = waitpid(pid, &probe_status, WNOHANG | WNOWAIT);
  if (probe == pid) return true;
  if (probe == 0) return false;
#if defined(__APPLE__)
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(pid)};
  struct kinfo_proc information {};
  std::size_t size = sizeof(information);
  if (sysctl(mib, 4, &information, &size, nullptr, 0) == 0 && size != 0) {
    return information.kp_proc.p_stat == SZOMB;
  }
  struct proc_bsdinfo bsd {};
  const int length = proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &bsd, sizeof(bsd));
  if (length != static_cast<int>(sizeof(bsd))) return false;
  return bsd.pbi_status == SZOMB;
#else
  std::string stat_text;
  std::string error;
  if (!fs_read_file("/proc/" + std::to_string(pid) + "/stat", stat_text, error)) return false;
  const std::size_t close = stat_text.rfind(')');
  if (close == std::string::npos) return false;
  std::size_t position = close + 1;
  while (position < stat_text.size() && stat_text[position] == ' ') ++position;
  return position < stat_text.size() && stat_text[position] == 'Z';
#endif
}

}  // namespace

std::int64_t process_current_pid() { return static_cast<std::int64_t>(getpid()); }

std::int64_t process_parent_pid() { return static_cast<std::int64_t>(getppid()); }

ProcessStart process_launch(const ProcessLaunch& launch) {
  ProcessStart result;
  if (launch.executable.empty()) {
    result.error = "process launch requires an executable path";
    return result;
  }
  const std::string executable = resolve_executable(launch.executable);
  std::vector<std::string> argument_storage;
  argument_storage.push_back(executable);
  for (const std::string& argument : launch.arguments) argument_storage.push_back(argument);
  std::vector<char*> arguments;
  for (std::string& entry : argument_storage) arguments.push_back(entry.data());
  arguments.push_back(nullptr);

  const std::vector<std::string> environment_storage = build_environment(launch.environment);
  std::vector<char*> environment;
  for (const std::string& entry : environment_storage) environment.push_back(const_cast<char*>(entry.c_str()));
  environment.push_back(nullptr);

  const int input = open("/dev/null", O_RDONLY);
  if (input < 0) {
    result.error = "cannot open the null device: " + std::string(std::strerror(errno));
    return result;
  }
  const std::string log_path = launch.log_path.empty() ? std::string("/dev/null") : launch.log_path;
  const int output = open(log_path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (output < 0) {
    result.error = "cannot open the log file: " + std::string(std::strerror(errno));
    close_fd(input);
    return result;
  }

  int failure_pipe[2] = {-1, -1};
  if (pipe(failure_pipe) != 0) {
    result.error = "cannot create the exec status pipe: " + std::string(std::strerror(errno));
    close_fd(input);
    close_fd(output);
    return result;
  }
  set_close_on_exec(failure_pipe[0]);
  set_close_on_exec(failure_pipe[1]);

  const pid_t child = fork();
  if (child < 0) {
    result.error = "cannot fork the process: " + std::string(std::strerror(errno));
    close_fd(input);
    close_fd(output);
    close_fd(failure_pipe[0]);
    close_fd(failure_pipe[1]);
    return result;
  }
  if (child == 0) {
    close_fd(failure_pipe[0]);
    setsid();
    if (!launch.working_directory.empty()) {
      if (chdir(launch.working_directory.c_str()) != 0) {
        const int code = errno;
        if (write(failure_pipe[1], &code, sizeof(code)) < 0) {
        }
        _exit(127);
      }
    }
    dup2(input, STDIN_FILENO);
    dup2(output, STDOUT_FILENO);
    dup2(output, STDERR_FILENO);
    close_fd(input);
    close_fd(output);
    execve(executable.c_str(), arguments.data(), environment.data());
    const int code = errno;
    if (write(failure_pipe[1], &code, sizeof(code)) < 0) {
    }
    _exit(127);
  }

  close_fd(input);
  close_fd(output);
  close_fd(failure_pipe[1]);
  int child_errno = 0;
  const ssize_t received = read(failure_pipe[0], &child_errno, sizeof(child_errno));
  close_fd(failure_pipe[0]);
  if (received > 0) {
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    result.error = "cannot start \"" + launch.executable + "\": " + std::string(std::strerror(child_errno));
    return result;
  }
  result.started = true;
  result.pid = static_cast<std::int64_t>(child);
  return result;
}

bool process_is_alive(std::int64_t pid) {
  if (pid <= 0) return false;
  if (kill(static_cast<pid_t>(pid), 0) != 0) return errno == EPERM;
  return !process_is_zombie(static_cast<pid_t>(pid));
}

bool process_wait_for(std::int64_t pid, int timeout_millis, int& exit_code) {
  exit_code = -1;
  if (pid <= 0) return false;
  const std::int64_t deadline = clock_monotonic_millis() + (timeout_millis <= 0 ? 600000 : timeout_millis);
  for (;;) {
    int status = 0;
    const pid_t result = waitpid(static_cast<pid_t>(pid), &status, WNOHANG);
    if (result == static_cast<pid_t>(pid)) {
      exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : (128 + WTERMSIG(status));
      return true;
    }
    if (result < 0 && errno == ECHILD) {
      exit_code = 0;
      return true;
    }
    if (clock_monotonic_millis() >= deadline) return false;
    sleep_millis(25);
  }
}

void process_reap(std::int64_t pid) {
  if (pid <= 0) return;
  int status = 0;
  while (waitpid(static_cast<pid_t>(pid), &status, WNOHANG) < 0 && errno == EINTR) {
  }
}

bool process_start_time_millis(std::int64_t pid, std::int64_t& epoch_millis) {
  epoch_millis = 0;
  if (pid <= 0) return false;
  return read_start_time_from_proc(static_cast<pid_t>(pid), epoch_millis);
}

bool process_executable_path(std::string& out) {
  out.clear();
#if defined(__APPLE__)
  std::uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  if (size == 0) return false;
  std::vector<char> buffer(size, '\0');
  if (_NSGetExecutablePath(buffer.data(), &size) != 0) return false;
  char resolved[PATH_MAX];
  if (realpath(buffer.data(), resolved) == nullptr) return false;
  out = resolved;
  return !out.empty();
#else
  std::vector<char> buffer(1024, '\0');
  for (;;) {
    const ssize_t length = readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
    if (length < 0) return false;
    if (static_cast<std::size_t>(length) < buffer.size() - 1) {
      buffer.resize(static_cast<std::size_t>(length));
      out.assign(buffer.data(), buffer.size());
      return !out.empty();
    }
    if (buffer.size() >= 65536) return false;
    buffer.resize(buffer.size() * 2);
  }
#endif
}

StopRequest process_request_graceful_stop(std::int64_t pid) {
  StopRequest request;
  if (pid <= 0) {
    request.detail = "invalid pid " + std::to_string(pid);
    return request;
  }
  if (kill(static_cast<pid_t>(pid), SIGTERM) == 0) {
    request.requested = true;
    request.detail = "SIGTERM sent to " + std::to_string(pid);
    return request;
  }
  request.detail = "SIGTERM failed for " + std::to_string(pid) + ": " + std::string(std::strerror(errno));
  return request;
}

StopRequest process_request_force_stop(std::int64_t pid) {
  StopRequest request;
  if (pid <= 0) {
    request.detail = "invalid pid " + std::to_string(pid);
    return request;
  }
  if (kill(-static_cast<pid_t>(pid), SIGKILL) != 0 && kill(static_cast<pid_t>(pid), SIGKILL) != 0) {
    request.detail = "SIGKILL failed for " + std::to_string(pid) + ": " + std::string(std::strerror(errno));
    return request;
  }
  request.requested = true;
  request.detail = "SIGKILL sent to " + std::to_string(pid);
  return request;
}

std::string process_manual_kill_command(std::int64_t pid) { return "kill -9 " + std::to_string(pid); }

}  // namespace platform
}  // namespace cli
}  // namespace gda
