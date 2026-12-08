#include "platform/process.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <wchar.h>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>

namespace gda {
namespace cli {
namespace platform {
namespace {

std::wstring utf8_to_wide(std::string_view text) {
  if (text.empty()) return std::wstring();
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
  if (length <= 0) return std::wstring();
  std::wstring wide(static_cast<std::size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
  return wide;
}

std::string wide_to_utf8(std::wstring_view text) {
  if (text.empty()) return std::string();
  const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                         nullptr, nullptr);
  if (length <= 0) return std::string();
  std::string narrow(static_cast<std::size_t>(length), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), narrow.data(), length, nullptr,
                      nullptr);
  return narrow;
}

std::string win32_error_message(unsigned long code) {
  wchar_t* buffer = nullptr;
  const DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                          FORMAT_MESSAGE_IGNORE_INSERTS,
                                      nullptr, code, 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
  std::string message;
  if (length > 0 && buffer != nullptr) {
    message = wide_to_utf8(std::wstring_view(buffer, length));
    while (!message.empty() && (message.back() == '\n' || message.back() == '\r' || message.back() == ' ')) {
      message.pop_back();
    }
  }
  LocalFree(buffer);
  if (message.empty()) message = "win32 error " + std::to_string(code);
  return message;
}

struct HandleGuard {
  HANDLE handle = INVALID_HANDLE_VALUE;

  HandleGuard() = default;
  explicit HandleGuard(HANDLE value) : handle(value) {}
  HandleGuard(const HandleGuard&) = delete;
  HandleGuard& operator=(const HandleGuard&) = delete;
  ~HandleGuard() {
    if (handle != INVALID_HANDLE_VALUE && handle != nullptr) CloseHandle(handle);
  }
  bool valid() const { return handle != INVALID_HANDLE_VALUE && handle != nullptr; }
};

struct AttributeList {
  STARTUPINFOEXW startup{};
  std::vector<char> storage;
  bool ready = false;

  AttributeList() { startup.StartupInfo.cb = sizeof(STARTUPINFOEXW); }
  AttributeList(const AttributeList&) = delete;
  AttributeList& operator=(const AttributeList&) = delete;
  ~AttributeList() {
    if (ready) DeleteProcThreadAttributeList(startup.lpAttributeList);
  }

  bool attach(HANDLE* handles, std::size_t count) {
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    if (size == 0) return false;
    storage.assign(size, 0);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size) == FALSE) return false;
    ready = true;
    return UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles,
                                     count * sizeof(HANDLE), nullptr, nullptr) != FALSE;
  }
};

std::wstring quote_argument(std::wstring_view argument) {
  const bool needs_quotes = argument.empty() || argument.find_first_of(L" \t\n\v\"") != std::wstring_view::npos;
  if (!needs_quotes) return std::wstring(argument);
  std::wstring quoted;
  quoted.push_back(L'"');
  std::size_t index = 0;
  for (;;) {
    std::size_t backslashes = 0;
    while (index < argument.size() && argument[index] == L'\\') {
      ++index;
      ++backslashes;
    }
    if (index == argument.size()) {
      quoted.append(backslashes * 2, L'\\');
      break;
    }
    const wchar_t current = argument[index];
    if (current == L'"') {
      quoted.append(backslashes * 2 + 1, L'\\');
      quoted.push_back(L'"');
    } else {
      quoted.append(backslashes, L'\\');
      quoted.push_back(current);
    }
    ++index;
  }
  quoted.push_back(L'"');
  return quoted;
}

bool build_environment_block(const std::vector<std::pair<std::string, std::string>>& overrides,
                             std::wstring& block) {
  std::vector<std::wstring> entries;
  LPWCH current = GetEnvironmentStringsW();
  if (current != nullptr) {
    for (LPWCH cursor = current; *cursor != L'\0'; cursor += wcslen(cursor) + 1) {
      entries.push_back(std::wstring(cursor));
    }
    FreeEnvironmentStringsW(current);
  }
  for (const std::pair<std::string, std::string>& item : overrides) {
    const std::wstring name = utf8_to_wide(item.first);
    const std::wstring prefix = name + L"=";
    bool replaced = false;
    for (std::wstring& entry : entries) {
      if (entry.size() >= prefix.size() && _wcsnicmp(entry.c_str(), prefix.c_str(), prefix.size()) == 0) {
        entry = prefix + utf8_to_wide(item.second);
        replaced = true;
      }
    }
    if (!replaced) entries.push_back(prefix + utf8_to_wide(item.second));
  }
  if (entries.empty()) return false;
  block.clear();
  for (const std::wstring& entry : entries) {
    block.append(entry);
    block.push_back(L'\0');
  }
  block.push_back(L'\0');
  return true;
}

bool process_in_job() {
  BOOL inside = FALSE;
  if (IsProcessInJob(GetCurrentProcess(), nullptr, &inside) == FALSE) return false;
  return inside != FALSE;
}

std::vector<DWORD> child_processes(DWORD parent) {
  std::vector<DWORD> children;
  const HandleGuard snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
  if (!snapshot.valid()) return children;
  PROCESSENTRY32W entry{};
  entry.dwSize = sizeof(PROCESSENTRY32W);
  if (Process32FirstW(snapshot.handle, &entry) == FALSE) return children;
  do {
    if (entry.th32ParentProcessID == parent) children.push_back(entry.th32ProcessID);
  } while (Process32NextW(snapshot.handle, &entry) != FALSE);
  return children;
}

void terminate_subtree(DWORD pid, std::size_t& terminated) {
  for (const DWORD child : child_processes(pid)) terminate_subtree(child, terminated);
  HANDLE handle = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
  if (handle == nullptr) return;
  if (TerminateProcess(handle, 1) != FALSE) ++terminated;
  CloseHandle(handle);
}

struct WindowCloseContext {
  DWORD pid = 0;
  std::size_t windows = 0;
};

BOOL CALLBACK close_window(HWND window, LPARAM parameter) {
  WindowCloseContext* context = reinterpret_cast<WindowCloseContext*>(parameter);
  DWORD owner = 0;
  GetWindowThreadProcessId(window, &owner);
  if (owner != context->pid) return TRUE;
  PostMessageW(window, WM_CLOSE, 0, 0);
  ++context->windows;
  return TRUE;
}

}  // namespace

ProcessStart process_launch(const ProcessLaunch& launch) {
  ProcessStart result;
  if (launch.executable.empty()) {
    result.error = "process launch requires an executable path";
    return result;
  }
  std::wstring command_line = quote_argument(utf8_to_wide(launch.executable));
  for (const std::string& argument : launch.arguments) {
    command_line.push_back(L' ');
    command_line += quote_argument(utf8_to_wide(argument));
  }

  SECURITY_ATTRIBUTES security{};
  security.nLength = sizeof(SECURITY_ATTRIBUTES);
  security.bInheritHandle = TRUE;
  const HandleGuard input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (!input.valid()) {
    result.error = "cannot open the null device: " + win32_error_message(GetLastError());
    return result;
  }
  const std::wstring log_path = utf8_to_wide(launch.log_path);
  const HandleGuard output(
      launch.log_path.empty()
          ? CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &security, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, nullptr)
          : CreateFileW(log_path.c_str(), FILE_APPEND_DATA,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &security, OPEN_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, nullptr));
  if (!output.valid()) {
    result.error = launch.log_path.empty()
                       ? "cannot open the null device: " + win32_error_message(GetLastError())
                       : "cannot open the log file: " + win32_error_message(GetLastError());
    return result;
  }

  AttributeList attributes;
  attributes.startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  attributes.startup.StartupInfo.hStdInput = input.handle;
  attributes.startup.StartupInfo.hStdOutput = output.handle;
  attributes.startup.StartupInfo.hStdError = output.handle;
  HANDLE inherit_handles[2] = {input.handle, output.handle};
  const bool handle_list = attributes.attach(inherit_handles, input.handle == output.handle ? 1u : 2u);

  DWORD flags = DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT;
  if (handle_list) flags |= EXTENDED_STARTUPINFO_PRESENT;
  if (process_in_job()) flags |= CREATE_BREAKAWAY_FROM_JOB;

  std::wstring environment_block;
  const bool has_environment = build_environment_block(launch.environment, environment_block);
  const std::wstring application = utf8_to_wide(launch.executable);
  const std::wstring directory = utf8_to_wide(launch.working_directory);
  PROCESS_INFORMATION info{};

  BOOL created = CreateProcessW(application.c_str(), command_line.data(), nullptr, nullptr, TRUE, flags,
                                has_environment ? static_cast<LPVOID>(environment_block.data()) : nullptr,
                                directory.empty() ? nullptr : directory.c_str(),
                                &attributes.startup.StartupInfo, &info);
  DWORD error_code = created != FALSE ? 0 : GetLastError();
  if (created == FALSE && (flags & CREATE_BREAKAWAY_FROM_JOB) != 0) {
    flags &= ~CREATE_BREAKAWAY_FROM_JOB;
    created = CreateProcessW(application.c_str(), command_line.data(), nullptr, nullptr, TRUE, flags,
                             has_environment ? static_cast<LPVOID>(environment_block.data()) : nullptr,
                             directory.empty() ? nullptr : directory.c_str(), &attributes.startup.StartupInfo,
                             &info);
    error_code = created != FALSE ? 0 : GetLastError();
  }
  if (created == FALSE) {
    result.error = "cannot start \"" + launch.executable + "\": " + win32_error_message(error_code) +
                   " (error " + std::to_string(error_code) + ")";
    return result;
  }
  const HandleGuard process_handle(info.hProcess);
  const HandleGuard thread_handle(info.hThread);
  result.started = true;
  result.pid = static_cast<std::int64_t>(info.dwProcessId);
  return result;
}

std::int64_t process_current_pid() { return static_cast<std::int64_t>(GetCurrentProcessId()); }

std::int64_t process_parent_pid() {
  const DWORD self = GetCurrentProcessId();
  const HandleGuard snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
  if (!snapshot.valid()) return 0;
  PROCESSENTRY32W entry{};
  entry.dwSize = sizeof(PROCESSENTRY32W);
  if (Process32FirstW(snapshot.handle, &entry) == FALSE) return 0;
  do {
    if (entry.th32ProcessID == self) return static_cast<std::int64_t>(entry.th32ParentProcessID);
  } while (Process32NextW(snapshot.handle, &entry) != FALSE);
  return 0;
}

bool process_is_alive(std::int64_t pid) {
  if (pid <= 0) return false;
  const HandleGuard handle(
      OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid)));
  if (!handle.valid()) return GetLastError() == ERROR_ACCESS_DENIED;
  return WaitForSingleObject(handle.handle, 0) == WAIT_TIMEOUT;
}

void process_reap(std::int64_t pid) { (void)pid; }

bool process_wait_for(std::int64_t pid, int timeout_millis, int& exit_code) {
  exit_code = -1;
  if (pid <= 0) return false;
  const HandleGuard handle(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                       static_cast<DWORD>(pid)));
  if (!handle.valid()) return false;
  const DWORD wait = WaitForSingleObject(handle.handle, timeout_millis <= 0 ? INFINITE : static_cast<DWORD>(timeout_millis));
  if (wait != WAIT_OBJECT_0) return false;
  DWORD code = 0;
  if (GetExitCodeProcess(handle.handle, &code) == FALSE) return false;
  exit_code = static_cast<int>(code);
  return true;
}

bool process_start_time_millis(std::int64_t pid, std::int64_t& epoch_millis) {
  epoch_millis = 0;
  if (pid <= 0) return false;
  const HandleGuard handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid)));
  if (!handle.valid()) return false;
  FILETIME creation{};
  FILETIME exit_time{};
  FILETIME kernel{};
  FILETIME user{};
  if (GetProcessTimes(handle.handle, &creation, &exit_time, &kernel, &user) == FALSE) return false;
  ULARGE_INTEGER ticks{};
  ticks.LowPart = creation.dwLowDateTime;
  ticks.HighPart = creation.dwHighDateTime;
  const std::int64_t since_unix = static_cast<std::int64_t>(ticks.QuadPart) - 116444736000000000LL;
  std::int64_t millis = since_unix / 10000;
  if (since_unix < 0 && since_unix % 10000 != 0) --millis;
  epoch_millis = millis;
  return true;
}

bool process_executable_path(std::string& out) {
  out.clear();
  std::wstring buffer(1024, L'\0');
  for (;;) {
    const DWORD written = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (written == 0) return false;
    if (written < buffer.size()) {
      buffer.resize(written);
      out = wide_to_utf8(buffer);
      return !out.empty();
    }
    if (buffer.size() >= 32768) return false;
    buffer.resize(buffer.size() * 2);
  }
}

StopRequest process_request_graceful_stop(std::int64_t pid) {
  StopRequest request;
  if (pid <= 0) {
    request.detail = "invalid pid " + std::to_string(pid);
    return request;
  }
  WindowCloseContext context;
  context.pid = static_cast<DWORD>(pid);
  EnumWindows(close_window, reinterpret_cast<LPARAM>(&context));
  if (context.windows == 0) {
    request.detail = "no window to close for pid " + std::to_string(pid) + "; graceful stop skipped";
    return request;
  }
  request.requested = true;
  request.detail =
      "WM_CLOSE posted to " + std::to_string(context.windows) + " window(s) of pid " + std::to_string(pid);
  return request;
}

StopRequest process_request_force_stop(std::int64_t pid) {
  StopRequest request;
  if (pid <= 0) {
    request.detail = "invalid pid " + std::to_string(pid);
    return request;
  }
  std::size_t terminated = 0;
  terminate_subtree(static_cast<DWORD>(pid), terminated);
  request.requested = terminated > 0;
  if (request.requested) {
    request.detail = "TerminateProcess sent to " + std::to_string(terminated) + " process(es) starting at pid " +
                     std::to_string(pid);
    return request;
  }
  request.detail = "no process handle for pid " + std::to_string(pid);
  return request;
}

std::string process_manual_kill_command(std::int64_t pid) {
  return "taskkill /F /T /PID " + std::to_string(pid);
}

}  // namespace platform
}  // namespace cli
}  // namespace gda
