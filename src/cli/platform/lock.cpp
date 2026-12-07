#include "platform/lock.hpp"

#include "platform/platform.hpp"
#include "platform/process.hpp"

#include <cstdlib>
#include <string>

namespace gda {
namespace cli {
namespace platform {
namespace {

bool parse_lock_owner(std::string_view text, std::int64_t& pid) {
  std::string digits;
  for (const char ch : text) {
    if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') continue;
    if (ch < '0' || ch > '9') return false;
    digits.push_back(ch);
  }
  if (digits.empty() || digits.size() > 18) return false;
  pid = std::strtoll(digits.c_str(), nullptr, 10);
  return pid > 0;
}

bool steal_stale_lock(std::string_view path, std::int64_t stale_millis) {
  std::int64_t modified = 0;
  if (!fs_file_mtime_millis(path, modified)) return false;
  if (clock_now_millis() - modified < stale_millis) return false;
  std::string content;
  std::string error;
  if (!fs_read_file(path, content, error)) return false;
  std::int64_t holder = 0;
  if (parse_lock_owner(content, holder) && process_is_alive(holder)) return false;
  return fs_remove_file(path, error);
}

}  // namespace

LockAttempt lock_acquire(std::string_view path, std::int64_t timeout_millis, std::int64_t stale_millis) {
  LockAttempt attempt;
  std::string error;
  if (!fs_make_directories(path_parent(path), error)) {
    attempt.outcome = LockOutcome::Failed;
    attempt.error = error;
    return attempt;
  }
  const std::string owner = std::to_string(process_current_pid());
  const std::int64_t deadline = clock_monotonic_millis() + timeout_millis;
  bool stolen = false;
  for (;;) {
    const FileCreateResult created = fs_create_exclusive(path, owner, error);
    if (created == FileCreateResult::Created) {
      attempt.outcome = LockOutcome::Acquired;
      return attempt;
    }
    if (created == FileCreateResult::Failed) {
      attempt.outcome = LockOutcome::Failed;
      attempt.error = error;
      return attempt;
    }
    if (clock_monotonic_millis() >= deadline) {
      if (!stolen && steal_stale_lock(path, stale_millis)) {
        stolen = true;
        continue;
      }
      attempt.outcome = LockOutcome::Busy;
      return attempt;
    }
    sleep_millis(kLockRetryIntervalMillis);
  }
}

void lock_release(std::string_view path) {
  std::string error;
  fs_remove_file(path, error);
}

}  // namespace platform
}  // namespace cli
}  // namespace gda
