#include "platform/platform.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>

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

bool is_separator(char ch) { return ch == '\\' || ch == '/'; }

std::atomic<bool> g_interrupted(false);

BOOL WINAPI console_handler(DWORD event) {
  if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT || event == CTRL_CLOSE_EVENT) {
    g_interrupted.store(true);
    return TRUE;
  }
  return FALSE;
}

void set_interrupted() { g_interrupted.store(true); }

}  // namespace

char path_separator() { return '\\'; }

bool path_is_absolute(std::string_view path) {
  if (path.size() >= 3 && path[1] == ':' && is_separator(path[2])) return true;
  if (path.size() >= 2 && is_separator(path[0]) && is_separator(path[1])) return true;
  return false;
}

std::string path_join(std::string_view left, std::string_view right) {
  if (right.empty()) return std::string(left);
  if (path_is_absolute(right)) return std::string(right);
  if (left.empty()) return std::string(right);
  std::string result(left);
  while (result.size() > 1 && is_separator(result.back())) result.pop_back();
  result += '\\';
  result.append(right);
  return result;
}

std::string path_normalize(std::string_view path) {
  std::string text(path);
  for (char& ch : text) {
    if (ch == '/') ch = '\\';
  }
  if (text.empty()) return std::string(".");
  std::string prefix;
  if (text.size() >= 2 && text[0] == '\\' && text[1] == '\\') {
    prefix = "\\\\";
    text = text.substr(2);
  } else if (text.size() >= 3 && text[1] == ':' && text[2] == '\\') {
    prefix = text.substr(0, 3);
    text = text.substr(3);
  } else if (text.size() >= 2 && text[1] == ':') {
    prefix = text.substr(0, 2);
    text = text.substr(2);
  } else if (text[0] == '\\') {
    prefix = "\\";
    text = text.substr(1);
  }
  std::vector<std::string> parts;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t end = text.find('\\', start);
    const std::string segment =
        end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    if (segment == "..") {
      if (!parts.empty()) parts.pop_back();
    } else if (!segment.empty() && segment != ".") {
      parts.push_back(segment);
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
  std::string result = prefix;
  for (std::size_t index = 0; index < parts.size(); ++index) {
    if (index > 0) result += '\\';
    result += parts[index];
  }
  if (result.empty()) return std::string(".");
  if (result.size() == 2 && result[1] == ':') result += '\\';
  return result;
}

std::string path_key(std::string_view path) {
  std::string result = path_normalize(path);
  for (char& ch : result) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return result;
}

std::string path_parent(std::string_view path) {
  std::string text = path_normalize(path);
  const std::size_t position = text.find_last_of('\\');
  if (position == std::string::npos) return std::string(".");
  if (position == 2 && text.size() >= 3 && text[1] == ':') return text.substr(0, 3);
  if (position == 0) return std::string("\\");
  return text.substr(0, position);
}

std::string path_filename(std::string_view path) {
  std::string text = path_normalize(path);
  const std::size_t position = text.find_last_of('\\');
  return position == std::string::npos ? text : text.substr(position + 1);
}

std::string path_extension(std::string_view path) {
  const std::string name = path_filename(path);
  const std::size_t position = name.find_last_of('.');
  if (position == std::string::npos || position == 0) return std::string();
  return name.substr(position);
}

bool fs_exists(std::string_view path) {
  return GetFileAttributesW(utf8_to_wide(path).c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool fs_is_directory(std::string_view path) {
  const DWORD attributes = GetFileAttributesW(utf8_to_wide(path).c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool fs_read_file(std::string_view path, std::string& out, std::string& error) {
  out.clear();
  error.clear();
  HANDLE handle = CreateFileW(utf8_to_wide(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    error = win32_error_message(GetLastError());
    return false;
  }
  LARGE_INTEGER size;
  if (!GetFileSizeEx(handle, &size)) {
    error = win32_error_message(GetLastError());
    CloseHandle(handle);
    return false;
  }
  out.reserve(static_cast<std::size_t>(size.QuadPart));
  char buffer[65536];
  while (true) {
    DWORD read = 0;
    if (!ReadFile(handle, buffer, sizeof(buffer), &read, nullptr)) {
      error = win32_error_message(GetLastError());
      CloseHandle(handle);
      return false;
    }
    if (read == 0) break;
    out.append(buffer, read);
  }
  CloseHandle(handle);
  return true;
}

bool fs_write_file(std::string_view path, std::string_view bytes, std::string& error) {
  error.clear();
  HANDLE handle = CreateFileW(utf8_to_wide(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    error = win32_error_message(GetLastError());
    return false;
  }
  std::size_t written_total = 0;
  while (written_total < bytes.size()) {
    const DWORD chunk = static_cast<DWORD>(
        std::min<std::size_t>(bytes.size() - written_total, 1u << 20));
    DWORD written = 0;
    if (!WriteFile(handle, bytes.data() + written_total, chunk, &written, nullptr)) {
      error = win32_error_message(GetLastError());
      CloseHandle(handle);
      return false;
    }
    written_total += written;
  }
  CloseHandle(handle);
  return true;
}

bool fs_make_directories(std::string_view path, std::string& error) {
  error.clear();
  const std::string normalized = path_normalize(path);
  if (normalized == "." || normalized == "\\") return true;
  std::size_t cursor = 0;
  if (normalized.size() >= 3 && normalized[1] == ':') cursor = 3;
  while (cursor <= normalized.size()) {
    const std::size_t separator = normalized.find('\\', cursor);
    const std::string current =
        separator == std::string::npos ? normalized : normalized.substr(0, separator);
    if (!current.empty() && !fs_is_directory(current)) {
      if (!CreateDirectoryW(utf8_to_wide(current).c_str(), nullptr)) {
        const DWORD code = GetLastError();
        if (code != ERROR_ALREADY_EXISTS) {
          error = win32_error_message(code);
          return false;
        }
        if (!fs_is_directory(current)) {
          error = "path exists and is not a directory: " + current;
          return false;
        }
      }
    }
    if (separator == std::string::npos) break;
    cursor = separator + 1;
  }
  return true;
}

bool fs_remove_file(std::string_view path, std::string& error) {
  error.clear();
  if (!DeleteFileW(utf8_to_wide(path).c_str())) {
    const DWORD code = GetLastError();
    if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return true;
    error = win32_error_message(code);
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
  if (!RemoveDirectoryW(utf8_to_wide(path).c_str())) {
    error = win32_error_message(GetLastError());
    return false;
  }
  return true;
}

bool fs_make_executable(std::string_view path, std::string& error) {
  (void)path;
  (void)error;
  return true;
}

bool fs_rename(std::string_view from, std::string_view to, std::string& error) {
  error.clear();
  if (!MoveFileExW(utf8_to_wide(from).c_str(), utf8_to_wide(to).c_str(), MOVEFILE_REPLACE_EXISTING)) {
    error = win32_error_message(GetLastError());
    return false;
  }
  return true;
}

bool fs_list_directory(std::string_view path, std::vector<std::string>& out, std::string& error) {
  out.clear();
  error.clear();
  const std::wstring pattern = utf8_to_wide(path_join(path, "*"));
  WIN32_FIND_DATAW data;
  HANDLE handle = FindFirstFileW(pattern.c_str(), &data);
  if (handle == INVALID_HANDLE_VALUE) {
    const DWORD code = GetLastError();
    if (code == ERROR_FILE_NOT_FOUND) return true;
    error = win32_error_message(code);
    return false;
  }
  do {
    const std::wstring name(data.cFileName);
    if (name == L"." || name == L"..") continue;
    out.push_back(wide_to_utf8(name));
  } while (FindNextFileW(handle, &data));
  FindClose(handle);
  std::sort(out.begin(), out.end());
  return true;
}

bool fs_current_directory(std::string& out, std::string& error) {
  error.clear();
  const DWORD required = GetCurrentDirectoryW(0, nullptr);
  if (required == 0) {
    error = win32_error_message(GetLastError());
    return false;
  }
  std::wstring buffer(static_cast<std::size_t>(required), L'\0');
  const DWORD written = GetCurrentDirectoryW(required, buffer.data());
  if (written == 0) {
    error = win32_error_message(GetLastError());
    return false;
  }
  buffer.resize(written);
  out = wide_to_utf8(buffer);
  return true;
}

FileCreateResult fs_create_exclusive(std::string_view path, std::string_view bytes, std::string& error) {
  error.clear();
  HANDLE handle = CreateFileW(utf8_to_wide(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    const DWORD code = GetLastError();
    if (code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS) return FileCreateResult::Exists;
    error = win32_error_message(code);
    return FileCreateResult::Failed;
  }
  std::size_t written_total = 0;
  while (written_total < bytes.size()) {
    const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - written_total, 1u << 20));
    DWORD written = 0;
    if (!WriteFile(handle, bytes.data() + written_total, chunk, &written, nullptr)) {
      error = win32_error_message(GetLastError());
      CloseHandle(handle);
      return FileCreateResult::Failed;
    }
    written_total += written;
  }
  CloseHandle(handle);
  return FileCreateResult::Created;
}

bool fs_file_mtime_millis(std::string_view path, std::int64_t& epoch_millis) {
  epoch_millis = 0;
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (!GetFileAttributesExW(utf8_to_wide(path).c_str(), GetFileExInfoStandard, &data)) return false;
  ULARGE_INTEGER ticks{};
  ticks.LowPart = data.ftLastWriteTime.dwLowDateTime;
  ticks.HighPart = data.ftLastWriteTime.dwHighDateTime;
  const std::int64_t since_unix = static_cast<std::int64_t>(ticks.QuadPart) - 116444736000000000LL;
  std::int64_t millis = since_unix / 10000;
  if (since_unix < 0 && since_unix % 10000 != 0) --millis;
  epoch_millis = millis;
  return true;
}

bool fs_replace_file(std::string_view from, std::string_view to, std::string& error) {
  error.clear();
  if (!MoveFileExW(utf8_to_wide(from).c_str(), utf8_to_wide(to).c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    error = win32_error_message(GetLastError());
    return false;
  }
  return true;
}

bool fs_replace_file_with_backup(std::string_view from, std::string_view to, std::string_view backup,
                                 std::string& error) {
  error.clear();
  if (!fs_exists(to)) return fs_replace_file(from, to, error);
  if (!ReplaceFileW(utf8_to_wide(to).c_str(), utf8_to_wide(from).c_str(), utf8_to_wide(backup).c_str(),
                    REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr)) {
    error = win32_error_message(GetLastError());
    return false;
  }
  return true;
}

std::string path_absolute(std::string_view path) {
  if (path_is_absolute(path)) return path_normalize(path);
  std::string current;
  std::string error;
  if (!fs_current_directory(current, error)) return path_normalize(path);
  return path_normalize(path_join(current, path));
}

bool env_get(std::string_view name, std::string& out) {
  const std::wstring wide_name = utf8_to_wide(name);
  const DWORD required = GetEnvironmentVariableW(wide_name.c_str(), nullptr, 0);
  if (required == 0) {
    out.clear();
    return GetLastError() != ERROR_ENVVAR_NOT_FOUND;
  }
  std::wstring buffer(static_cast<std::size_t>(required), L'\0');
  const DWORD written = GetEnvironmentVariableW(wide_name.c_str(), buffer.data(), required);
  if (written == 0 && GetLastError() == ERROR_ENVVAR_NOT_FOUND) {
    out.clear();
    return false;
  }
  buffer.resize(written);
  out = wide_to_utf8(buffer);
  return true;
}

bool env_get_non_empty(std::string_view name, std::string& out) {
  return env_get(name, out) && !out.empty();
}

bool env_set(std::string_view name, std::string_view value) {
  return SetEnvironmentVariableW(utf8_to_wide(name).c_str(), utf8_to_wide(value).c_str()) != 0;
}

std::string env_home_directory() {
  std::string value;
  if (env_get_non_empty("USERPROFILE", value)) return value;
  std::string drive;
  std::string tail;
  if (env_get_non_empty("HOMEDRIVE", drive) && env_get_non_empty("HOMEPATH", tail)) return drive + tail;
  return std::string();
}

std::string env_app_data_directory() {
  std::string value;
  if (env_get_non_empty("APPDATA", value)) return value;
  return env_home_directory();
}

std::string env_temp_directory() {
  std::string value;
  if (env_get_non_empty("TEMP", value)) return value;
  if (env_get_non_empty("TMP", value)) return value;
  return std::string(".");
}

std::vector<std::string> command_line_arguments(int argc, char** argv) {
  std::vector<std::string> result;
  int wide_count = 0;
  LPWSTR* wide_arguments = CommandLineToArgvW(GetCommandLineW(), &wide_count);
  if (wide_arguments != nullptr && wide_count > 0) {
    result.reserve(static_cast<std::size_t>(wide_count));
    for (int index = 0; index < wide_count; ++index) {
      result.push_back(wide_to_utf8(std::wstring_view(wide_arguments[index])));
    }
    LocalFree(wide_arguments);
    return result;
  }
  for (int index = 0; index < argc; ++index) {
    if (argv[index] != nullptr) result.push_back(std::string(argv[index]));
  }
  return result;
}

void sleep_millis(std::int64_t millis) {
  if (millis <= 0) return;
  Sleep(static_cast<DWORD>(millis));
}

void install_interrupt_handler() { SetConsoleCtrlHandler(console_handler, TRUE); }

void request_interrupt() { set_interrupted(); }

bool interrupted() { return g_interrupted.load(); }

void clear_interrupted() { g_interrupted.store(false); }

int interrupt_exit_code() { return 130; }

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
