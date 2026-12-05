#ifndef GODOT_AUTOPILOT_LOG_SYSTEM_HPP
#define GODOT_AUTOPILOT_LOG_SYSTEM_HPP

#include <chrono>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace godot_autopilot {

enum class LogLevel { Debug, Info, Warning, Error };
enum class LogCategory { System, Transport, Tools, Resources, Prompts };

struct LogEntry {
  std::chrono::system_clock::time_point timestamp;
  LogLevel level;
  LogCategory category;
  std::string message;
  std::string detail{};
  size_t serial = 0;
  std::string trace_id{};
  std::string span_id{};
};

struct ErrorPathEvent {
  std::string request_id;
  std::string method;
  int error_code = 0;
  std::string connection_id;
  std::string exception_type;
};

std::string format_error_path_detail(const ErrorPathEvent &event);
std::string classify_error_path_exception(const std::string &message);
void log_error_path(const ErrorPathEvent &event);

class LogSystem {
public:
  static constexpr int MAX_ENTRIES = 10000;
  static constexpr size_t MAX_DETAIL_CHARS = 8192;

  void log(LogLevel level, LogCategory category, const std::string &message);
  void log_detailed(LogLevel level, LogCategory category,
                    const std::string &summary, const std::string &detail);
  void log_detailed(LogLevel level, LogCategory category,
                    const std::string &summary, const std::string &detail,
                    const std::string &trace_id, const std::string &span_id);

  struct Query {
    LogLevel min_level = LogLevel::Debug;
    std::string filter_text;
    std::optional<LogCategory> category;
  };
  std::vector<LogEntry> query(const Query &q) const;
  std::vector<LogEntry> query_recent(size_t limit) const;

  std::vector<LogEntry> query_from(size_t start_index,
                                   size_t *next_index) const;
  size_t next_index() const;
  void level_counts(size_t counts[4]) const;

  static LogSystem &instance();

private:
  void drop_oldest_locked();

  std::deque<LogEntry> entries_;
  mutable std::mutex mutex_;
  size_t next_serial_ = 0;
  size_t level_counts_[4] = {0, 0, 0, 0};
};

} // namespace godot_autopilot

#endif
