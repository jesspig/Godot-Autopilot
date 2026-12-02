#include "server_context.hpp"
#include "config.hpp"
#include "core/observability/log_system.hpp"
#include "plugin_config.hpp"
#include <version.hpp>
#include "tools/base/register_all.hpp"
#include "tools/base/dispatch.hpp"
#include "tools/base/tool_catalog.hpp"
#include "util/bm25_index.hpp"
#include "core/observability/monitor.hpp"
#include <cstdlib>
#include <chrono>
#include <cctype>
#include <functional>
#include <atomic>
#include <exception>
#include <map>
#include <string_view>
#include <utility>
#include <vector>
#include <filesystem>
#include <memory>

#include "core/control/control_service.hpp"
#include "core/control/gcp_dispatcher.hpp"
#include "core/control/gcp_tool_arguments.hpp"
#include "core/control/invocation_service.hpp"
#include "core/control/trace_service.hpp"
#include "core/protocol/gcp_envelope.hpp"
#include "util/json_value.hpp"
#include "core/transport/api_token.hpp"
#include "core/path_util.hpp"
#include "core/storage/gda_home.hpp"
#include "core/transport/ipc_endpoint.hpp"
#include "core/transport/ipc_transport.hpp"
#include "core/transport/ipc_waiters.hpp"
#include "core/storage/project_store.hpp"
#include "core/storage/storage_paths.hpp"
#include "core/storage/instance_guard.hpp"
#include "core/storage/instance_registry.hpp"
#include "core/transport/port_recovery.hpp"
#include "util/api_host_context.hpp"

namespace godot_autopilot {

namespace {

using JsonValue = godot_autopilot::util::JsonValue;

bool is_loopback_host(std::string_view host) {
  return host == "127.0.0.1" || host == "::1" || host == "[::1]";
}

ServerContext *g_server_context_instance = nullptr;

void cleanup_stale_instance_records() {
  const int current_pid = util::api_host_process_id();
  for (const InstanceRecord &record : InstanceRegistry::list_all()) {
    if (record.pid == current_pid || record.instance_id.empty()) {
      continue;
    }
    if (process_is_alive(record.pid)) {
      continue;
    }
    port_recovery::remove_owned_socket(record.endpoints.ipc);
    InstanceRegistry::remove(record.instance_id);
  }
}

int64_t now_epoch_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

void populate_gcp_catalog(const ToolCatalog &source,
                          gda::control::CatalogService &destination) {
  const std::shared_ptr<ToolRegistry> registry = get_active_registry();
  const std::vector<std::string> aliases = source.alias_names();
  for (const ToolInfo &info : source.get_all_tools()) {
    SideEffect effect = SideEffect::None;
    if (registry != nullptr) {
      const std::shared_ptr<ToolBase> target = registry->find_any(info.name);
      if (target != nullptr) {
        effect = side_effect_of(*target);
      }
    }
    gda::control::CatalogEntry entry;
    entry.name = info.name;
    entry.description = info.description;
    entry.category = info.category;
    entry.tags = info.tags;
    for (const std::string &alias : aliases) {
      std::optional<ToolAlias> resolved;
      if (registry != nullptr) {
        resolved = registry->resolve_alias(alias);
      }
      if (resolved.has_value() && resolved->canonical == info.name) {
        entry.aliases.push_back(alias);
      }
    }
    entry.mutating = info.mutating;
    entry.high_risk = confirmation::required_for(effect);
    destination.add(entry);
  }
}

class GcpInvocationSink final : public gda::control::InvocationSink {
public:
  GcpInvocationSink(IpcWaiterSet *waiters, CommandQueue *queue,
                    gda::control::JobService *jobs,
                    std::function<void()> release_in_flight,
                    std::string instance_id)
      : waiters_(waiters),
        queue_(queue),
        jobs_(jobs),
        release_in_flight_(std::move(release_in_flight)),
        instance_id_(std::move(instance_id)) {}

  gda::control::InvocationResult
  dispatch(const gda::control::InvocationRequest &request) override {
    gda::control::InvocationResult result;
    if (waiters_ == nullptr || queue_ == nullptr || jobs_ == nullptr) {
      result.status = gda::gcp::Status::error;
      result.error = gda::gcp::ErrorCode::result_unknown;
      result.error_message = "GCP dispatch sink unavailable";
      return result;
    }
    const std::shared_ptr<ToolRegistry> registry = get_active_registry();
    const std::map<std::string, std::string> declared_types =
        godot_autopilot::control::gcp_declared_param_types(registry.get(),
                                                           request.tool);
    const godot_autopilot::control::GcpArgumentBuildResult assembled =
        godot_autopilot::control::build_gcp_tool_arguments(request.params,
                                                           declared_types);
    if (!assembled.ok) {
      result.status = gda::gcp::Status::error;
      result.error = gda::gcp::ErrorCode::result_unknown;
      result.error_message = assembled.error;
      return result;
    }
    JsonValue arguments = assembled.arguments;
    std::string traceparent = request.traceparent;
    if (!gda::gcp::valid_traceparent(traceparent)) {
      traceparent = gda::control::TraceService::make_traceparent(
          gda::control::TraceService::new_trace_id(),
          gda::control::TraceService::new_span_id());
    }
    const std::string task_id = jobs_->make_task_id();
    jobs_->create(request.instance_id, request.generation, task_id, 0,
                  now_epoch_ms());
    const std::string instance_id = request.instance_id;
    const std::int64_t generation = request.generation;
    const std::string tool = request.tool;
    const std::uint64_t connection_id = request.connection_id;
    const std::string request_id = request.request_id;
    const std::int64_t deadline_ms = request.deadline_ms > 0
                                         ? request.deadline_ms
                                         : gda::gcp::kDefaultDeadlineMs;
    bool spawned = false;
    auto released = std::make_shared<std::atomic<bool>>(false);
    auto release_once = [release = release_in_flight_, released]() {
      if (!released->exchange(true, std::memory_order_acq_rel) && release) {
        release();
      }
    };
    auto on_exception = [queue = queue_, jobs = jobs_, task_id, instance_id,
                         generation, release_once, request_id, connection_id]() {
      gda::gcp::GcpEnvelope envelope;
      envelope.v = gda::gcp::kEnvelopeVersion;
      envelope.kind = gda::gcp::Kind::response;
      envelope.id = request_id;
      envelope.instance_id = instance_id;
      envelope.status = gda::gcp::Status::error;
      envelope.error = gda::gcp::ErrorCode::result_unknown;
      envelope.error_message = "GCP worker exception";
      envelope.request_id = request_id;
      std::string frame;
      if (gda::control::GcpDispatcher::encode(envelope, frame)) {
        ipc_transport::ipc_transport_instance().queue_line(connection_id,
                                                           std::move(frame));
      }
      queue->submit([jobs, task_id, instance_id, generation, release_once]() {
        const gda::control::TaskKey key{instance_id, generation, task_id};
        jobs->fail(key, gda::gcp::ErrorCode::result_unknown,
                   "GCP worker exception", now_epoch_ms());
        release_once();
      });
    };
    try {
      spawned = waiters_->spawn(
          [tool, arguments, traceparent, deadline_ms, queue = queue_,
           jobs = jobs_, task_id, instance_id, generation, release_once](
              const auto &cancelled) {
            (void)traceparent;
            (void)deadline_ms;
            JsonValue payload(JsonValue::object_tag);
            try {
              payload = godot_autopilot::dispatch::call_handler(
                  tool, arguments,
                  godot_autopilot::dispatch::capture_depth_context());
              if (godot_autopilot::dispatch::has_deferred_marker(payload)) {
                payload = godot_autopilot::dispatch::resolve_deferred_wait(
                    tool, std::move(payload));
              }
            } catch (const std::exception &error) {
              payload = JsonValue(JsonValue::object_tag);
              payload["error"] = JsonValue(std::string(error.what()));
              payload["code"] = JsonValue("internal_error");
            } catch (...) {
              payload = JsonValue(JsonValue::object_tag);
              payload["error"] = JsonValue("unexpected C++ exception");
              payload["code"] = JsonValue("internal_error");
            }
            if (cancelled->load(std::memory_order_acquire)) {
              release_once();
              return;
            }
            gda::control::InvocationResult final;
            if (godot_autopilot::tool_result_is_error(payload)) {
              final.status = gda::gcp::Status::error;
              final.error = gda::gcp::ErrorCode::result_unknown;
              final.error_message = payload.Dump();
            } else {
              final.status = gda::gcp::Status::ok;
              final.payload = payload.Dump();
            }
            final.task_id = task_id;
            queue->submit([jobs, task_id, instance_id, generation,
                           final = std::move(final), release_once]() {
              const gda::control::TaskKey key{instance_id, generation, task_id};
              const std::int64_t now = now_epoch_ms();
              if (final.status == gda::gcp::Status::ok) {
                jobs->set_result(key, final.payload, now);
                jobs->advance(key, gda::gcp::TaskState::succeeded, now);
              } else {
                jobs->fail(key, final.error, final.error_message, now);
              }
              release_once();
            });
          }, on_exception);
    } catch (...) {
      spawned = false;
    }
    if (!spawned) {
      const gda::control::TaskKey key{instance_id, generation, task_id};
      jobs_->fail(key, gda::gcp::ErrorCode::result_unknown,
                  "GCP waiter unavailable", now_epoch_ms());
      result.status = gda::gcp::Status::error;
      result.error = gda::gcp::ErrorCode::result_unknown;
      result.error_message = "GCP waiter unavailable";
      return result;
    }
    result.status = gda::gcp::Status::pending;
    result.task_id = task_id;
    result.payload = "pending";
    return result;
  }

private:
  IpcWaiterSet *waiters_;
  CommandQueue *queue_;
  gda::control::JobService *jobs_;
  std::function<void()> release_in_flight_;
  std::string instance_id_;
};

} // namespace

ServerContext *ServerContext::instance() { return g_server_context_instance; }

int ServerContext::resolve_explicit_port() {
  const char *env_port = std::getenv("GODOT_AUTOPILOT_PORT");
  if (env_port == nullptr || *env_port == '\0') {
    return 0;
  }
  const int parsed = std::atoi(env_port);
  if (parsed <= 0 || parsed > 65535) {
    return 0;
  }
  return parsed;
}

int ServerContext::resolve_preferred_port() {
  const int saved_port = PluginConfig::load_port();
  if (saved_port <= 0 || saved_port > 65535) {
    return 0;
  }
  return saved_port;
}

std::string ServerContext::resolve_host() {
  const char *env = std::getenv("GODOT_AUTOPILOT_HOST");
  if (env && *env)
    return std::string(env);
  return "127.0.0.1";
}

ServerContext::ServerContext(CommandQueue &queue)
    : queue_(queue),
      catalog_(std::make_unique<ToolCatalog>()),
      bm25_index_(std::make_unique<Bm25Index>()) {
  const int explicit_port = resolve_explicit_port();
  const int preferred_port =
      explicit_port > 0 ? 0 : resolve_preferred_port();
  port_ = explicit_port > 0 ? explicit_port : preferred_port;
  host_ = resolve_host();
  g_server_context_instance = this;
  LogSystem::instance().log(LogLevel::Info, LogCategory::Transport,
                            "Native control plane configured on " + host_ +
                                ":" + std::to_string(port_));
  monitor::lifecycle("server_configure",
                     monitor::build_attrs({{"host", host_},
                                           {"port", std::to_string(port_)}}));
}

ServerContext::~ServerContext() {
  if (g_server_context_instance == this) {
    g_server_context_instance = nullptr;
  }
  if (running_ || gcp_dispatcher_) {
    stop();
  }
}

bool ServerContext::bind_transport() {
  const int explicit_port = resolve_explicit_port();
  const int preferred_port = resolve_preferred_port();
  if (explicit_port > 0) {
    port_ = explicit_port;
    port_assignment_.port = port_;
    port_assignment_.source = PortSource::kEnvExplicit;
  } else if (preferred_port > 0) {
    port_ = preferred_port;
    port_assignment_.port = port_;
    port_assignment_.source = PortSource::kConfigExplicit;
  } else {
    port_ = GDA_DEFAULT_PORT;
    port_assignment_.port = port_;
    port_assignment_.source = PortSource::kFirstRandom;
  }
  return true;
}

bool ServerContext::start() {
  std::string endpoint = host_ + ":" + std::to_string(port_);
  last_error_.clear();
  try {
    if (!is_loopback_host(host_)) {
      last_error_ = "refusing non-loopback listen address '" + host_ +
                    "': remote listening requires application authentication";
      LogSystem::instance().log(LogLevel::Error, LogCategory::Transport,
                                "Native control plane start rejected: " +
                                    last_error_);
      LogSystem::instance().log_detailed(
          LogLevel::Error, LogCategory::Transport,
          "Native control plane start rejected",
          "endpoint=" + endpoint + " msg=" + last_error_);
      monitor::error_event("server_start_failed", "server", last_error_);
      return false;
    }

    if (!instance_started_ && !InstanceGuard::multi_instance_allowed()) {
      const InstanceConflict conflict = InstanceGuard::detect(
          util::api_host_project_root(), util::api_host_process_id());
      if (conflict.conflict) {
        last_error_ = InstanceGuard::conflict_message(conflict);
        LogSystem::instance().log(LogLevel::Error, LogCategory::Transport,
                                  "Native control plane start rejected: " +
                                      last_error_);
        LogSystem::instance().log_detailed(
            LogLevel::Error, LogCategory::Transport,
            "Native control plane start rejected", "endpoint=" + endpoint +
                                                       " msg=" + last_error_);
        monitor::error_event("server_start_failed", "server", last_error_);
        return false;
      }
    }

    if (!bind_transport()) {
      last_error_ = "native control plane bind failed";
      LogSystem::instance().log(LogLevel::Error, LogCategory::Transport,
                                "Native control plane start rejected: " +
                                    last_error_);
      LogSystem::instance().log_detailed(
          LogLevel::Error, LogCategory::Transport,
          "Native control plane start rejected",
          "endpoint=" + endpoint + " msg=" + last_error_);
      rollback_start();
      monitor::error_event("server_start_failed", "server", last_error_);
      return false;
    }

    endpoint = host_ + ":" + std::to_string(port_);
    ipc_token_ = api_token::generate_token();
    if (ipc_token_.empty()) {
      LogSystem::instance().log(LogLevel::Error, LogCategory::Transport,
                                "IPC token generation failed; IPC will be "
                                "disabled");
    }
    if (!ipc_token_.empty()) {
#ifdef _WIN32
      std::string ipc_error;
      if (ipc_transport::ipc_transport_instance().listen_tcp(
              "127.0.0.1", 0, ipc_token_, ipc_error)) {
        LogSystem::instance().log(
            LogLevel::Info, LogCategory::Transport,
            "IPC transport listening on tcp 127.0.0.1:" +
                std::to_string(
                    ipc_transport::ipc_transport_instance().port()));
      } else {
        LogSystem::instance().log(
            LogLevel::Warning, LogCategory::Transport,
            "IPC transport unavailable: " + ipc_error);
      }
#else
      const std::string project_root = util::api_host_project_root();
      std::string project_name;
      const std::size_t slash = project_root.find_last_of("/\\");
      if (slash != std::string::npos && slash + 1 < project_root.size()) {
        project_name = project_root.substr(slash + 1);
      }
      const std::filesystem::path run_dir =
          std::filesystem::path(ProjectStore::root_dir()) / "run";
      const std::filesystem::path fallback_dir = run_dir;
      std::error_code ec;
      std::filesystem::create_directories(run_dir, ec);
      const std::string socket_path = ipc_endpoint::derive_socket_path(
          project_name, project_root, run_dir.string(), fallback_dir.string(),
          util::api_host_process_id(), ipc_endpoint::generate_socket_suffix());
      std::filesystem::create_directories(
          std::filesystem::path(socket_path).parent_path(), ec);
      std::string ipc_error;
      if (ipc_transport::ipc_transport_instance().listen_unix(
              socket_path, ipc_token_, ipc_error)) {
        LogSystem::instance().log(LogLevel::Info, LogCategory::Transport,
                                  "IPC transport listening: " + socket_path);
      } else {
        LogSystem::instance().log(LogLevel::Warning, LogCategory::Transport,
                                  "IPC transport unavailable: " + ipc_error);
      }
#endif
    }

    ipc_waiters_.open();
    gcp_instance_id_ =
        "gda-gcp-" + std::to_string(util::api_host_process_id());
    gcp_control_ = std::make_unique<gda::control::ControlService>();
    populate_gcp_catalog(*catalog_, gcp_control_->catalog());
    gcp_sink_ = std::make_unique<GcpInvocationSink>(
        &ipc_waiters_, &queue_, &gcp_control_->jobs(),
        []() {
          ipc_transport::ipc_transport_instance().release_in_flight();
        },
        gcp_instance_id_);
    gcp_dispatcher_ = std::make_unique<gda::control::GcpDispatcher>(
        *gcp_control_, gcp_instance_id_, gcp_sink_.get());
    ipc_transport::ipc_transport_instance().set_connection_close_handler(
        [this](std::uint64_t connection_id) {
          if (gcp_dispatcher_ != nullptr) {
            gcp_dispatcher_->close_connection(connection_id);
          }
        });

    const auto queue_protocol_error = [this](std::uint64_t connection_id,
                                             const std::string &message) {
      gda::gcp::GcpEnvelope envelope;
      envelope.v = gda::gcp::kEnvelopeVersion;
      envelope.kind = gda::gcp::Kind::response;
      envelope.id = "gcp-protocol-error";
      envelope.instance_id = gcp_instance_id_;
      envelope.status = gda::gcp::Status::error;
      envelope.error = gda::gcp::ErrorCode::result_unknown;
      envelope.error_message = message;
      envelope.request_id = std::string("unknown");
      std::string frame;
      if (gda::control::GcpDispatcher::encode(envelope, frame)) {
        ipc_transport::ipc_transport_instance().queue_line(connection_id,
                                                           std::move(frame));
      }
    };

    ipc_transport::ipc_transport_instance().set_line_handler(
        [this, &queue_protocol_error](std::uint64_t connection_id,
                                      const std::string &line) {
          auto &ipc = ipc_transport::ipc_transport_instance();
          JsonValue doc;
          try {
            doc = JsonValue::Parse(
                line, godot_autopilot::util::DuplicateKeyPolicy::strict,
                ipc_transport::ipc_parse_limits());
          } catch (...) {
            queue_protocol_error(connection_id, "message parse failed");
            return;
          }
          if (gcp_dispatcher_ == nullptr ||
              !gda::control::GcpDispatcher::looks_like_gcp(doc)) {
            queue_protocol_error(connection_id,
                                 "only GCP frames are supported");
            return;
          }
          if (!ipc.acquire_in_flight()) {
            gda::gcp::GcpEnvelope envelope;
            envelope.v = gda::gcp::kEnvelopeVersion;
            envelope.kind = gda::gcp::Kind::response;
            envelope.id = "gcp-backpressure";
            envelope.instance_id = gcp_instance_id_;
            envelope.method = "hello";
            envelope.trace.traceparent =
                gda::control::TraceService::make_traceparent(
                    gda::control::TraceService::new_trace_id(),
                    gda::control::TraceService::new_span_id());
            envelope.status = gda::gcp::Status::error;
            envelope.error = gda::gcp::ErrorCode::backpressure_exceeded;
            envelope.error_message = "too many in-flight IPC requests";
            envelope.request_id = std::string("unknown");
            std::string frame;
            if (gda::control::GcpDispatcher::encode(envelope, frame)) {
              ipc.queue_line(connection_id, std::move(frame));
            }
            return;
          }
          const gda::control::DispatchResult result =
              gcp_dispatcher_->handle_frame(connection_id, doc);
          if (!result.response_text.empty()) {
            ipc.queue_line(connection_id, result.response_text);
          }
          for (const gda::control::OutboxEntry &event :
               gcp_dispatcher_->drain_events()) {
            ipc.queue_line(event.connection_id, event.frame);
          }
          if (result.state != gda::control::DispatchState::awaiting) {
            ipc.release_in_flight();
          }
        });

    register_tools();
    populate_gcp_catalog(*catalog_, gcp_control_->catalog());

    if (!InstanceGuard::multi_instance_allowed()) {
      cleanup_stale_instance_records();
    }
    port_recovery::cleanup_stale_for_start(util::api_host_project_root(),
                                           util::api_host_process_id());
    write_instance_record();

    running_ = true;
    instance_started_ = true;
    if (gcp_dispatcher_ != nullptr && !instance_id_.empty()) {
      gcp_instance_id_ = instance_id_;
      gcp_dispatcher_->set_instance_id(instance_id_);
    }

    LogSystem::instance().log(LogLevel::Info, LogCategory::Transport,
                              "Native control plane started on " + host_ +
                                  ":" + std::to_string(port_));
    monitor::lifecycle("server_start",
                       monitor::build_attrs({{"host", host_},
                                             {"port", std::to_string(port_)}}));
    return true;
  } catch (const std::exception &e) {
    last_error_ = "transport start failed: " + std::string(typeid(e).name()) +
                  ": " + std::string(e.what());
    LogSystem::instance().log(LogLevel::Error, LogCategory::Transport,
                              "Native control plane start failed: " +
                                  last_error_);
    LogSystem::instance().log_detailed(
        LogLevel::Error, LogCategory::Transport,
        "Native control plane start failed",
        "endpoint=" + endpoint + " msg=" + last_error_);
    rollback_start();
    monitor::error_event("server_start_failed", "server", last_error_);
    return false;
  } catch (...) {
    std::string detail = "non-std exception";
    try {
      std::rethrow_exception(std::current_exception());
    } catch (const std::exception &e) {
      detail = std::string(typeid(e).name()) + ": " + std::string(e.what());
    } catch (...) {
    }
    last_error_ = "transport start failed: " + detail;
    LogSystem::instance().log(LogLevel::Error, LogCategory::Transport,
                              "Native control plane start failed: " +
                                  last_error_);
    LogSystem::instance().log_detailed(
        LogLevel::Error, LogCategory::Transport,
        "Native control plane start failed",
        "endpoint=" + endpoint + " msg=" + last_error_);
    rollback_start();
    monitor::error_event("server_start_failed", "server", last_error_);
    return false;
  }
}

void ServerContext::rollback_start() {
  running_ = false;
  ipc_transport::ipc_transport_instance().set_connection_close_handler({});
  ipc_waiters_.cancel();
  ipc_transport::ipc_transport_instance().stop();
  ipc_waiters_.join();
  gcp_dispatcher_.reset();
  gcp_sink_.reset();
  gcp_control_.reset();
  dispatch::clear_handlers();
  clear_active_registry();
  remove_instance_record();
  ipc_token_.clear();
}

void ServerContext::write_instance_record() {
  const std::string project_path = util::api_host_project_root();
  const int pid = util::api_host_process_id();
  const int64_t started_at = now_epoch_ms();
  InstanceRecord record;
  record.instance_id = "gda-" + ProjectStore::project_path_hash(project_path) +
                        "-" + std::to_string(pid) + "-" +
                        std::to_string(started_at);
  record.pid = pid;
  record.project_path = project_path;
  if (ipc_transport::ipc_transport_instance().is_listening()) {
    auto &ipc = ipc_transport::ipc_transport_instance();
    record.endpoints.ipc.kind = ipc.kind();
    record.endpoints.ipc.path = ipc.bound_path();
    record.endpoints.ipc.host = ipc.host();
    record.endpoints.ipc.port = ipc.port();
    record.endpoints.ipc.token = ipc_token_;
    record.endpoints.ipc.protocol = "gcp-native";
    record.endpoints.ipc.framing = "length-prefixed-json";
    record.endpoints.ipc.auth = "token";
    record.endpoints.ipc.version = 1;
    record.endpoints.ipc.dev = ipc.bound_dev();
    record.endpoints.ipc.ino = ipc.bound_ino();
    record.endpoints.ipc.pid = pid;
    record.endpoints.ipc.created_at = started_at;
    record.endpoints.ipc.present = true;
  }
  record.gda_home = HomeResolver::gda_home();
  record.started_at = started_at;
  record.version = GDA_VERSION;
  if (!InstanceRegistry::write(record)) {
    LogSystem::instance().log(LogLevel::Error, LogCategory::System,
                              "Instance registry write failed for instance " +
                                  record.instance_id);
    return;
  }
  instance_id_ = record.instance_id;
}

void ServerContext::remove_instance_record() {
  if (instance_id_.empty()) {
    return;
  }
  if (!InstanceRegistry::remove(instance_id_)) {
    LogSystem::instance().log(LogLevel::Warning, LogCategory::System,
                              "Instance registry entry removal failed: " +
                                  instance_id_);
  }
  instance_id_.clear();
}

void ServerContext::stop() {
  ipc_transport::ipc_transport_instance().set_connection_close_handler({});
  ipc_waiters_.cancel();
  ipc_transport::ipc_transport_instance().stop();
  if (!running_ && !gcp_dispatcher_) {
    ipc_waiters_.join();
    gcp_dispatcher_.reset();
    gcp_sink_.reset();
    gcp_control_.reset();
    ipc_token_.clear();
    return;
  }
  running_ = false;
  LogSystem::instance().log(LogLevel::Info, LogCategory::Transport,
                            "Native control plane stopping");
  ipc_waiters_.join();
  gcp_dispatcher_.reset();
  gcp_sink_.reset();
  gcp_control_.reset();
  dispatch::clear_handlers();
  clear_active_registry();
  remove_instance_record();
  ipc_token_.clear();
  LogSystem::instance().log(LogLevel::Info, LogCategory::Transport,
                            "Native control plane stopped");
  monitor::lifecycle("server_stop",
                     monitor::build_attrs({{"host", host_},
                                           {"port", std::to_string(port_)}}));
}

int ServerContext::get_port() const { return port_; }

const std::string &ServerContext::get_host() const { return host_; }

bool ServerContext::is_running() const { return running_; }

void ServerContext::register_tools() {
  const ToolSurface surface = resolve_tool_surface();
  install_tool_handlers(queue_, *catalog_, *bm25_index_, port_, surface);
  monitor::lifecycle(
      "tool_surface",
      monitor::build_attrs(
          {{"surface", surface == ToolSurface::Full ? "full" : "meta"}}));
}

} // namespace godot_autopilot