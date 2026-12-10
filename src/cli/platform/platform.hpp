#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gda {
namespace cli {
namespace platform {

char path_separator();
bool path_is_absolute(std::string_view path);
std::string path_join(std::string_view left, std::string_view right);
std::string path_absolute(std::string_view path);
std::string path_normalize(std::string_view path);
std::string path_key(std::string_view path);
std::string path_parent(std::string_view path);
std::string path_filename(std::string_view path);
std::string path_extension(std::string_view path);

bool crypto_random_bytes(void* buffer, std::size_t size);

bool fs_exists(std::string_view path);
bool fs_is_directory(std::string_view path);
bool fs_read_file(std::string_view path, std::string& out, std::string& error);
bool fs_write_file(std::string_view path, std::string_view bytes, std::string& error);
bool fs_make_directories(std::string_view path, std::string& error);
bool fs_remove_file(std::string_view path, std::string& error);
bool fs_remove_tree(std::string_view path, std::string& error);
bool fs_rename(std::string_view from, std::string_view to, std::string& error);
bool fs_make_executable(std::string_view path, std::string& error);
bool fs_list_directory(std::string_view path, std::vector<std::string>& out, std::string& error);
bool fs_current_directory(std::string& out, std::string& error);
bool read_stdin_all(std::string& out, std::string& error);

enum class FileCreateResult { Created, Exists, Failed };

FileCreateResult fs_create_exclusive(std::string_view path, std::string_view bytes, std::string& error);
bool fs_file_mtime_millis(std::string_view path, std::int64_t& epoch_millis);
bool fs_replace_file(std::string_view from, std::string_view to, std::string& error);
bool fs_replace_file_with_backup(std::string_view from, std::string_view to, std::string_view backup,
                                 std::string& error);

bool env_get(std::string_view name, std::string& out);
bool env_get_non_empty(std::string_view name, std::string& out);
bool env_set(std::string_view name, std::string_view value);
std::string env_home_directory();
std::string env_app_data_directory();
std::string env_temp_directory();

std::int64_t clock_now_millis();
std::int64_t clock_monotonic_millis();
std::string clock_format_iso_millis(std::int64_t epoch_millis);
bool clock_parse_iso_millis(std::string_view text, std::int64_t& epoch_millis);

void sleep_millis(std::int64_t millis);

std::vector<std::string> command_line_arguments(int argc, char** argv);
void install_interrupt_handler();
void request_interrupt();
bool interrupted();
void clear_interrupted();
int interrupt_exit_code();

bool write_stdout(std::string_view bytes);
bool write_stderr(std::string_view bytes);

}  // namespace platform
}  // namespace cli
}  // namespace gda
