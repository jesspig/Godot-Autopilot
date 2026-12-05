#ifndef GODOT_AUTOPILOT_JOB_WAIT_HPP
#define GODOT_AUTOPILOT_JOB_WAIT_HPP

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

#include "core/control/control_service.hpp"
#include "core/control/job_service.hpp"
#include "util/json_value.hpp"

namespace godot_autopilot {
namespace job_wait {

constexpr const char *kDeferredKey = "__gda_job_task";
constexpr const char *kOwner = gda::control::kDeferredTaskOwner;
constexpr std::size_t kMaxConcurrent = 16;
constexpr std::int64_t kExpiryGraceMs = 2000;
constexpr std::int64_t kDefaultTimeoutMs = 3000;

inline std::int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

inline gda::control::ControlService &standalone_control_service() {
  static gda::control::ControlService instance;
  return instance;
}

inline gda::control::JobService &service() {
  gda::control::JobService *injected = gda::control::active_job_service();
  return injected != nullptr ? *injected : standalone_control_service().jobs();
}

inline std::mutex &mutex() {
  static std::mutex instance;
  return instance;
}

inline std::string start(const std::string &kind, std::int64_t request_id,
                         std::int64_t timeout_ms, const std::string &detail,
                         const std::string &fixed_task_id = std::string()) {
  const std::int64_t now = now_ms();
  std::lock_guard<std::mutex> lock(mutex());
  service().expire(now);
  std::size_t active = 0;
  const std::vector<gda::control::TaskRecord> existing =
      service().list(kOwner, 0);
  for (const gda::control::TaskRecord &item : existing) {
    if (!gda::gcp::is_terminal_task(item.state)) {
      ++active;
    }
  }
  if (active >= kMaxConcurrent) {
    return std::string();
  }
  const gda::control::TaskRecord record =
      service().create(kOwner, 0, fixed_task_id,
                       timeout_ms + kExpiryGraceMs, now, kind, request_id,
                       detail, timeout_ms);
  service().advance(record.key, gda::gcp::TaskState::running, now);
  return record.key.task_id;
}

inline bool bind(const std::string &task_id, std::int64_t request_id) {
  std::lock_guard<std::mutex> lock(mutex());
  return service().bind_request(gda::control::TaskKey{kOwner, 0, task_id},
                                request_id);
}

inline std::optional<gda::control::TaskRecord> get(const std::string &task_id) {
  std::lock_guard<std::mutex> lock(mutex());
  return service().get(gda::control::TaskKey{kOwner, 0, task_id});
}

inline std::optional<gda::control::TaskRecord>
by_request(std::int64_t request_id) {
  std::lock_guard<std::mutex> lock(mutex());
  service().expire(now_ms());
  return service().find_by_request(request_id);
}

inline bool cancel(const std::string &task_id) {
  std::lock_guard<std::mutex> lock(mutex());
  return service().request_cancel(gda::control::TaskKey{kOwner, 0, task_id},
                                  now_ms());
}

inline bool finish(const std::string &task_id,
                   const godot_autopilot::util::JsonValue &result) {
  std::lock_guard<std::mutex> lock(mutex());
  return service().set_result(gda::control::TaskKey{kOwner, 0, task_id},
                              result.Dump(), now_ms());
}

inline bool fail(const std::string &task_id, const std::string &message) {
  std::lock_guard<std::mutex> lock(mutex());
  return service().fail(gda::control::TaskKey{kOwner, 0, task_id},
                        gda::gcp::ErrorCode::result_unknown, message, now_ms());
}

inline bool release(const std::string &task_id) {
  std::lock_guard<std::mutex> lock(mutex());
  return service().erase(gda::control::TaskKey{kOwner, 0, task_id});
}

inline void clear() {
  std::lock_guard<std::mutex> lock(mutex());
  const std::vector<gda::control::TaskRecord> existing =
      service().list(kOwner, 0);
  for (const gda::control::TaskRecord &item : existing) {
    service().erase(item.key);
  }
}

inline bool is_deferred(const godot_autopilot::util::JsonValue &result) {
  if (!result.IsObject()) {
    return false;
  }
  const godot_autopilot::util::JsonValue *task = result.Find(kDeferredKey);
  return task != nullptr && task->IsString() && !task->GetString().empty();
}

inline std::string task_id_of(const godot_autopilot::util::JsonValue &result) {
  if (!is_deferred(result)) {
    return std::string();
  }
  return result.Find(kDeferredKey)->GetString();
}

inline std::int64_t
request_id_of(const godot_autopilot::util::JsonValue &result) {
  if (!result.IsObject()) {
    return 0;
  }
  const godot_autopilot::util::JsonValue *request_id =
      result.Find("request_id");
  return (request_id != nullptr && request_id->IsInt())
             ? request_id->GetInt()
             : 0;
}

inline std::int64_t timeout_of(const godot_autopilot::util::JsonValue &result,
                               std::int64_t fallback = kDefaultTimeoutMs) {
  if (!result.IsObject()) {
    return fallback;
  }
  const godot_autopilot::util::JsonValue *timeout = result.Find("timeout_ms");
  return (timeout != nullptr && timeout->IsInt() && timeout->GetInt() > 0)
             ? timeout->GetInt()
             : fallback;
}

inline godot_autopilot::util::JsonValue
mark(const std::string &task_id, std::int64_t request_id,
     std::int64_t timeout_ms) {
  godot_autopilot::util::JsonValue result(
      godot_autopilot::util::JsonValue::object_tag);
  result[kDeferredKey] = godot_autopilot::util::JsonValue(task_id);
  if (request_id != 0) {
    result["request_id"] = godot_autopilot::util::JsonValue(request_id);
  }
  result["timeout_ms"] = godot_autopilot::util::JsonValue(timeout_ms);
  return result;
}

inline std::string game_task_id(std::int64_t job_id) {
  return "game-" + std::to_string(job_id);
}

inline std::optional<std::int64_t> game_id_of(const std::string &task_id) {
  const std::string prefix = "game-";
  if (task_id.compare(0, prefix.size(), prefix) != 0) {
    return std::nullopt;
  }
  const std::string digits = task_id.substr(prefix.size());
  if (digits.empty()) {
    return std::nullopt;
  }
  std::size_t consumed = 0;
  std::int64_t value = 0;
  try {
    value = std::stoll(digits, &consumed);
  } catch (...) {
    return std::nullopt;
  }
  if (consumed != digits.size() || value <= 0) {
    return std::nullopt;
  }
  return value;
}

inline std::int64_t next_game_id() {
  static std::atomic<std::int64_t> counter{1};
  return counter.fetch_add(1);
}

struct GameInfo {
  std::int64_t request_id = 0;
  std::int64_t started_ms = 0;
  std::int64_t timeout_ms = 0;
  std::string op;
};

inline std::optional<GameInfo> game_info(std::int64_t job_id) {
  const std::optional<gda::control::TaskRecord> record =
      get(game_task_id(job_id));
  if (!record.has_value()) {
    return std::nullopt;
  }
  GameInfo info;
  info.request_id = record->request_id;
  info.started_ms = record->created_at_ms;
  info.timeout_ms = std::max<std::int64_t>(0, record->ttl_ms - kExpiryGraceMs);
  info.op = record->detail;
  return info;
}

} // namespace job_wait
} // namespace godot_autopilot

#endif
