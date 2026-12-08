#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace gda {
namespace cli {
namespace platform {

constexpr std::int64_t kLockRetryIntervalMillis = 50;
constexpr std::int64_t kLockDefaultTimeoutMillis = 2000;
constexpr std::int64_t kLockDefaultStaleMillis = 10000;

enum class LockOutcome { Acquired, Busy, Failed };

struct LockAttempt {
  LockOutcome outcome = LockOutcome::Failed;
  std::string error;
};

LockAttempt lock_acquire(std::string_view path, std::int64_t timeout_millis, std::int64_t stale_millis);
void lock_release(std::string_view path);

}  // namespace platform
}  // namespace cli
}  // namespace gda
