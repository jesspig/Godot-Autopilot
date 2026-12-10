#ifndef GODOT_AUTOPILOT_DOMAIN_HOOKS_HPP
#define GODOT_AUTOPILOT_DOMAIN_HOOKS_HPP

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "util/json_value.hpp"

namespace godot_autopilot {
namespace domain_hooks {

using DeferredWaitHook =
    std::function<godot_autopilot::util::JsonValue(const godot_autopilot::util::JsonValue &,
                                                   int64_t)>;
using ObserveCaptureHook = std::function<godot_autopilot::util::JsonValue()>;
using DebuggerLogCountHook = std::function<size_t()>;
using DebuggerLogTextHook = std::function<std::string(size_t)>;
using CaptureBase64Hook = std::function<std::string(const uint8_t *, size_t)>;

struct CaptureSaveRequest {
  bool save = false;
  std::string save_dir;
};

struct DebuggerSessionHandle {
  int32_t id = -1;
  bool valid = false;
  bool active = false;
  bool breaked = false;
  bool ready = false;
  bool scene_ready = false;
  std::function<void(const std::string &, const std::string &)> send;
  void send_message(const std::string &name, const std::string &data) const {
    if (send) {
      send(name, data);
    }
  }
};

class DebuggerSessionBackend {
public:
  virtual ~DebuggerSessionBackend() = default;
  virtual std::vector<int32_t> session_ids() const = 0;
  virtual DebuggerSessionHandle session(int32_t id) const = 0;
  virtual bool session_ready(int32_t id) const = 0;
  virtual bool session_scene_ready(int32_t id) const = 0;
  virtual void forget_ready_session(int32_t id) = 0;
  virtual bool broadcast(const std::string &command,
                         const std::string &payload_json) const = 0;
  virtual bool reload_scripts(int32_t id,
                              const std::string &paths_json) const = 0;
};

struct SessionReadinessView {
  bool extension_responded = false;
  bool ready = false;
  bool scene_ready = false;
  int hello_attempts = 0;
};

using CaptureSaveHook = std::function<godot_autopilot::util::JsonValue(
    const std::vector<uint8_t> &, const CaptureSaveRequest &)>;
using SessionReadinessHook = std::function<SessionReadinessView(int32_t)>;

inline std::map<std::string, DeferredWaitHook> &deferred_wait_hooks() {
  static std::map<std::string, DeferredWaitHook> hooks;
  return hooks;
}

inline void register_deferred_wait(const std::string &kind, DeferredWaitHook hook) {
  deferred_wait_hooks()[kind] = std::move(hook);
}

inline const DeferredWaitHook *deferred_wait(const std::string &kind) {
  const auto found = deferred_wait_hooks().find(kind);
  return found == deferred_wait_hooks().end() ? nullptr : &found->second;
}

inline ObserveCaptureHook &observe_capture_hook() {
  static ObserveCaptureHook hook;
  return hook;
}

inline void set_observe_capture_hook(ObserveCaptureHook hook) {
  observe_capture_hook() = std::move(hook);
}

inline std::shared_ptr<const DebuggerSessionBackend> &debugger_session_backend() {
  static std::shared_ptr<const DebuggerSessionBackend> backend;
  return backend;
}

inline void set_debugger_session_backend(std::shared_ptr<const DebuggerSessionBackend> backend) {
  debugger_session_backend() = std::move(backend);
}

inline DebuggerLogCountHook &debugger_log_count_hook() {
  static DebuggerLogCountHook hook;
  return hook;
}

inline DebuggerLogTextHook &debugger_error_text_hook() {
  static DebuggerLogTextHook hook;
  return hook;
}

inline DebuggerLogTextHook &debugger_output_text_hook() {
  static DebuggerLogTextHook hook;
  return hook;
}

inline void set_debugger_log_hooks(DebuggerLogCountHook count,
                                   DebuggerLogTextHook errors,
                                   DebuggerLogTextHook outputs) {
  debugger_log_count_hook() = std::move(count);
  debugger_error_text_hook() = std::move(errors);
  debugger_output_text_hook() = std::move(outputs);
}

inline size_t debugger_log_count() {
  const DebuggerLogCountHook &hook = debugger_log_count_hook();
  return hook ? hook() : 0;
}

inline std::string debugger_new_error_text(size_t before) {
  const DebuggerLogTextHook &hook = debugger_error_text_hook();
  return hook ? hook(before) : std::string();
}

inline std::string debugger_new_output_text(size_t before) {
  const DebuggerLogTextHook &hook = debugger_output_text_hook();
  return hook ? hook(before) : std::string();
}

inline CaptureBase64Hook &capture_base64_hook() {
  static CaptureBase64Hook hook;
  return hook;
}

inline CaptureSaveHook &capture_save_hook() {
  static CaptureSaveHook hook;
  return hook;
}

inline void set_capture_hooks(CaptureBase64Hook base64, CaptureSaveHook save) {
  capture_base64_hook() = std::move(base64);
  capture_save_hook() = std::move(save);
}

inline std::string capture_base64(const uint8_t *data, size_t len) {
  const CaptureBase64Hook &hook = capture_base64_hook();
  return hook ? hook(data, len) : std::string();
}

inline godot_autopilot::util::JsonValue
save_capture_bytes(const std::vector<uint8_t> &bytes,
                   const CaptureSaveRequest &request) {
  const CaptureSaveHook &hook = capture_save_hook();
  if (!hook) {
    return godot_autopilot::util::JsonValue("capture save hook unavailable");
  }
  return hook(bytes, request);
}

inline SessionReadinessHook &session_readiness_hook() {
  static SessionReadinessHook hook;
  return hook;
}

inline void set_session_readiness_hook(SessionReadinessHook hook) {
  session_readiness_hook() = std::move(hook);
}

inline SessionReadinessView session_readiness(int32_t id) {
  const SessionReadinessHook &hook = session_readiness_hook();
  return hook ? hook(id) : SessionReadinessView{};
}

constexpr int kMaxHelloAttempts = 32;

inline bool hello_handshake_in_progress(const SessionReadinessView &state) {
  return !state.extension_responded && state.hello_attempts < kMaxHelloAttempts;
}

inline const char *ready_diagnosis(const SessionReadinessView &state) {
  if (state.ready && state.scene_ready) return "ready";
  if (state.ready && !state.scene_ready) return "scene_not_ready";
  if (!state.extension_responded) {
    return hello_handshake_in_progress(state) ? "pending/negotiating"
                                              : "extension_not_loaded";
  }
  return "ready_lost";
}

} // namespace domain_hooks
} // namespace godot_autopilot

#endif
