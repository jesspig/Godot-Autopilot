#ifndef GODOT_AUTOPILOT_IPC_WAITERS_HPP
#define GODOT_AUTOPILOT_IPC_WAITERS_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace godot_autopilot {

class IpcWaiterSet {
public:
  using CancellationToken = std::shared_ptr<std::atomic<bool>>;
  using Task = std::function<void(const CancellationToken &)>;
  using ExceptionHandler = std::function<void()>;

  void open();
  void set_exception_handler(ExceptionHandler handler);
  bool spawn(Task task, ExceptionHandler on_exception = ExceptionHandler());
  void cancel();
  void join();
  std::size_t size() const;

private:
  struct Waiter {
    std::thread thread;
    CancellationToken cancelled;
    bool done{false};
  };

  void reap_finished();

  ExceptionHandler exception_handler_;
  mutable std::mutex mutex_;
  std::unordered_map<std::uint64_t, Waiter> waiters_;
  std::uint64_t next_id_{1};
  bool stopping_{true};
};

inline void IpcWaiterSet::set_exception_handler(ExceptionHandler handler) {
  std::lock_guard<std::mutex> lock(mutex_);
  exception_handler_ = std::move(handler);
}

inline void IpcWaiterSet::open() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!waiters_.empty()) {
    throw std::logic_error("cannot reopen IPC waiter set with active waiters");
  }
  stopping_ = false;
}

inline bool IpcWaiterSet::spawn(Task task, ExceptionHandler on_exception) {
  if (!task) {
    throw std::invalid_argument("IPC waiter task must not be empty");
  }
  reap_finished();
  std::lock_guard<std::mutex> lock(mutex_);
  if (stopping_) {
    return false;
  }
  const std::uint64_t id = next_id_++;
  CancellationToken cancelled = std::make_shared<std::atomic<bool>>(false);
  waiters_.emplace(id, Waiter{std::thread{}, cancelled, false});
  auto it = waiters_.find(id);
  try {
    it->second.thread = std::thread(
        [this, id, cancelled, task = std::move(task),
         on_exception = std::move(on_exception)]() mutable {
          struct Completion {
            IpcWaiterSet *owner;
            std::uint64_t waiter_id;
            bool failed = true;
            ExceptionHandler fallback;
            ~Completion() {
              if (failed) {
                ExceptionHandler handler;
                {
                  std::lock_guard<std::mutex> lock(owner->mutex_);
                  handler = owner->exception_handler_;
                }
                if (!handler) {
                  handler = fallback;
                }
                if (handler) {
                  handler();
                }
              }
              std::lock_guard<std::mutex> lock(owner->mutex_);
              const auto entry = owner->waiters_.find(waiter_id);
              if (entry != owner->waiters_.end()) {
                entry->second.done = true;
              }
            }
          } completion{this, id, true, std::move(on_exception)};
          try {
            task(cancelled);
            completion.failed = false;
          } catch (...) {
          }
        });
  } catch (...) {
    waiters_.erase(it);
    throw;
  }
  return true;
}

inline void IpcWaiterSet::cancel() {
  std::lock_guard<std::mutex> lock(mutex_);
  stopping_ = true;
  for (auto &entry : waiters_) {
    entry.second.cancelled->store(true, std::memory_order_release);
  }
}

inline void IpcWaiterSet::join() {
  std::unordered_map<std::uint64_t, Waiter> pending;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
    pending.swap(waiters_);
  }
  for (auto &entry : pending) {
    if (entry.second.thread.joinable()) {
      entry.second.thread.join();
    }
  }
}

inline std::size_t IpcWaiterSet::size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return waiters_.size();
}

inline void IpcWaiterSet::reap_finished() {
  std::vector<std::thread> finished;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = waiters_.begin(); it != waiters_.end();) {
      if (!it->second.done) {
        ++it;
        continue;
      }
      finished.push_back(std::move(it->second.thread));
      it = waiters_.erase(it);
    }
  }
  for (std::thread &thread : finished) {
    if (thread.joinable()) {
      thread.join();
    }
  }
}

} // namespace godot_autopilot

#endif
