#include "tools/base/debugger_access.hpp"
#include "tools/base/domain_hooks.hpp"
#include "tools/base/ready_policy.hpp"
#include "runtime/gda_protocol.hpp"
#include <cstdint>
#include <godot_cpp/classes/editor_debugger_session.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/string.hpp>
#include "util/json_value.hpp"
#include "util/variant_json.hpp"
#include <mutex>
#include <string>
#include <vector>

namespace godot_autopilot {

namespace {

std::mutex g_request_backend_mtx;
std::shared_ptr<const DebuggerRequestBackend> g_request_backend;

std::shared_ptr<const DebuggerRequestBackend> request_backend() {
  std::lock_guard<std::mutex> lock(g_request_backend_mtx);
  return g_request_backend;
}

std::shared_ptr<const domain_hooks::DebuggerSessionBackend> session_backend() {
  return domain_hooks::debugger_session_backend();
}

std::vector<DebuggerSessionSnapshot> engine_sessions() {
  std::vector<DebuggerSessionSnapshot> snapshots;
  auto backend = session_backend();
  if (!backend) {
    return snapshots;
  }
  for (int32_t id : backend->session_ids()) {
    const domain_hooks::DebuggerSessionHandle session = backend->session(id);
    if (!session.valid) {
      continue;
    }
    snapshots.push_back({id, session.active, backend->session_ready(id),
                         backend->session_scene_ready(id)});
  }
  return snapshots;
}

} // namespace

void set_debugger_request_backend(
    std::shared_ptr<const DebuggerRequestBackend> backend) {
  std::lock_guard<std::mutex> lock(g_request_backend_mtx);
  g_request_backend = std::move(backend);
}

void clear_debugger_request_backend() {
  std::lock_guard<std::mutex> lock(g_request_backend_mtx);
  g_request_backend.reset();
}

bool debugger_capture_initialized() {
  return request_backend() != nullptr || session_backend() != nullptr;
}

bool debugger_send_request(const std::string &payload, int32_t session_id) {
  if (auto backend = request_backend()) {
    return backend->send_request(session_id, payload);
  }
  auto backend = session_backend();
  if (!backend) {
    return false;
  }
  const domain_hooks::DebuggerSessionHandle session = backend->session(session_id);
  if (!(session.valid && session.active)) {
    return false;
  }
  session.send_message(std::string(GDA_MSG_REQUEST), payload);
  return true;
}

std::vector<int32_t> debugger_active_session_ids() {
  auto backend = request_backend();
  const auto snapshots = backend ? backend->sessions() : engine_sessions();
  std::vector<int32_t> ids;
  for (const auto &snapshot : snapshots) {
    if (snapshot.active) {
      ids.push_back(snapshot.id);
    }
  }
  return ids;
}

std::vector<int32_t> debugger_request_ready_session_ids() {
  auto backend = request_backend();
  const auto snapshots = backend ? backend->sessions() : engine_sessions();
  std::vector<int32_t> ids;
  for (const auto &snapshot : snapshots) {
    (void)is_broadcast_eligible;
    if (snapshot.active && snapshot.ready) {
      ids.push_back(snapshot.id);
    }
  }
  return ids;
}

int32_t debugger_active_session_count() {
  return static_cast<int32_t>(debugger_active_session_ids().size());
}

int32_t debugger_ready_session_count() {
  auto backend = request_backend();
  const auto snapshots = backend ? backend->sessions() : engine_sessions();
  int32_t count = 0;
  for (const auto &snapshot : snapshots) {
    if (snapshot.active && snapshot.ready) {
      ++count;
    }
  }
  return count;
}

int32_t debugger_scene_ready_session_count() {
  auto backend = request_backend();
  const auto snapshots = backend ? backend->sessions() : engine_sessions();
  int32_t count = 0;
  for (const auto &snapshot : snapshots) {
    if (snapshot.active && snapshot.scene_ready) {
      ++count;
    }
  }
  return count;
}

bool debugger_broadcast_engine_command(const godot::String &command,
                                       const godot::Array &data) {
  auto backend = session_backend();
  if (!backend) {
    return false;
  }
  const std::string command_text(command.utf8().get_data());
  return backend->broadcast(command_text, VariantJson::serialize(data).Dump());
}

godot_autopilot::util::JsonValue build_cancel_request_body(int64_t request_id) {
  godot_autopilot::util::JsonValue cancel_body(godot_autopilot::util::JsonValue::object_tag);
  cancel_body[GDA_FIELD_REQUEST_ID] = godot_autopilot::util::JsonValue(request_id);
  cancel_body[GDA_FIELD_OP] = godot_autopilot::util::JsonValue(std::string(GDA_OP_CANCEL));
  cancel_body[GDA_FIELD_IS_CANCEL] = godot_autopilot::util::JsonValue(true);
  godot_autopilot::util::JsonValue params(godot_autopilot::util::JsonValue::object_tag);
  params[GDA_FIELD_REQUEST_ID] = godot_autopilot::util::JsonValue(request_id);
  cancel_body[GDA_FIELD_PARAMS] = std::move(params);
  return cancel_body;
}

void debugger_send_cancel(int32_t session_id, int64_t request_id) {
  if (auto backend = request_backend()) {
    backend->send_cancel(session_id, request_id);
    return;
  }
  auto backend = session_backend();
  if (!backend) {
    return;
  }
  const domain_hooks::DebuggerSessionHandle session = backend->session(session_id);
  if (!(session.valid && session.active)) {
    return;
  }
  const godot_autopilot::util::JsonValue cancel_body = build_cancel_request_body(request_id);
  session.send_message(std::string(GDA_MSG_REQUEST), cancel_body.Dump());
}

std::vector<int32_t> debugger_breaked_session_ids() {
  std::vector<int32_t> ids;
  auto backend = session_backend();
  if (!backend) {
    return ids;
  }
  for (int32_t id : backend->session_ids()) {
    const domain_hooks::DebuggerSessionHandle session = backend->session(id);
    if (session.valid && session.active && session.breaked)
      ids.push_back(id);
  }
  return ids;
}

void debugger_continue_session(int32_t session_id) {
  auto backend = session_backend();
  if (!backend) {
    return;
  }
  const domain_hooks::DebuggerSessionHandle session = backend->session(session_id);
  if (!(session.valid && session.active && session.breaked))
    return;
  session.send_message("continue", std::string());
}

bool debugger_reload_scripts(int32_t session_id,
                              const std::vector<std::string> &script_paths) {
  auto backend = session_backend();
  if (!backend) {
    return false;
  }
  const domain_hooks::DebuggerSessionHandle session = backend->session(session_id);
  if (!(session.valid && session.active && backend->session_ready(session_id)))
    return false;
  godot_autopilot::util::JsonValue paths(godot_autopilot::util::JsonValue::array_tag);
  for (const std::string &path : script_paths) {
    paths.PushBack(godot_autopilot::util::JsonValue(path));
  }
  return backend->reload_scripts(session_id, paths.Dump());
}

} // namespace godot_autopilot
