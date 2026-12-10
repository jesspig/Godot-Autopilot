#include "core/command_queue.hpp"
#include "core/config.hpp"
#include "util/input_guards.hpp"
#include "core/observability/log_persist.hpp"
#include "core/observability/log_system.hpp"
#include "core/observability/monitor.hpp"
#include "core/observability/sanitize_policy.hpp"
#include "core/observability/trace_recorder.hpp"
#include "core/export_guard.hpp"
#include "tools/base/dispatch.hpp"
#include "tools/base/domain_hooks.hpp"
#include "tools/base/job_wait.hpp"
#include "tools/base/register_all.hpp"
#include "tools/base/tool_surface.hpp"
#include "tools/base/runtime_ops.hpp"
#include "tools/base/tool_invoke.hpp"
#include "tools/base/tool_spec.hpp"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <future>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace godot_autopilot {
namespace dispatch {

namespace {


thread_local int g_depth = 0;

constexpr std::size_t kErrorArgsPreviewBytes = 256;
constexpr std::size_t kTraceArgsTextBytes = 512;

std::string truncate_utf8_prefix(const std::string &text,
                                 std::size_t max_bytes) {
  if (text.size() <= max_bytes) {
    return text;
  }
  std::size_t cut = max_bytes;
  while (cut > 0 &&
         (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) {
    --cut;
  }
  return text.substr(0, cut);
}

std::string sanitized_args_preview(const godot_autopilot::util::JsonValue &args) {
  const SanitizeResult sanitized =
      TraceRecorder::sanitize_args(args.Dump(), sanitize_policy::enabled());
  return godot_autopilot::util::JsonValue::SanitizeUtf8(
      truncate_utf8_prefix(sanitized.text, kErrorArgsPreviewBytes));
}

void record_dispatch_exception(const std::string &name,
                               const godot_autopilot::util::JsonValue &args,
                               const godot_autopilot::util::JsonValue &result) {
  std::string trace = tools::current_trace_id();
  if (trace.empty()) {
    trace = TraceRecorder::new_trace_id();
  }
  const std::string span = TraceRecorder::new_span_id();
  const SanitizeResult sanitized =
      TraceRecorder::sanitize_args(args.Dump(), sanitize_policy::enabled());
  const int64_t wall = TraceRecorder::wall_now_ms();
  TraceEvent event;
  event.trace_id = trace;
  event.span_id = span;
  event.parent_span = tools::current_span_id();
  event.session_id = LogPersist::instance().session_id();
  event.tool = name;
  event.depth = tools::invoke_depth();
  event.thread = tools::invoke_thread_label();
  event.wall_start_ms = wall;
  event.wall_end_ms = wall;
  event.auth = "ok";
  event.ok = false;
  event.error_code = "internal";
  event.args_digest = sanitized.text;
  event.args_truncated = sanitized.truncated;
  event.result_size = static_cast<int64_t>(result.Dump().size());
  event.name = name;
  event.thread_id = TraceRecorder::current_thread_id();
  event.monotonic_ns = TraceRecorder::monotonic_now_ns();
  event.error_type = "internal";
  std::string args_text =
      truncate_utf8_prefix(sanitized.text, kTraceArgsTextBytes);
  monitor::tool_call(
      std::move(event), LogLevel::Error,
      "tool invoke " + name + " -> error internal",
      "trace=" + trace + " span=" + span + " depth=" +
          std::to_string(tools::invoke_depth()) +
          " queue=0ms args=" + args_text + " err=internal");
}

void log_alias_hit(const ToolAlias &alias) {
  LogSystem::instance().log(
      LogLevel::Warning, LogCategory::Tools,
      "tool alias '" + alias.name + "' resolved to '" + alias.canonical + "'");
}

std::optional<ToolAlias> resolve_tool_alias(const std::string &name) {
  const SurfacePtr surface = acquire_tool_surface();
  if (!surface || !surface->registry) {
    return std::nullopt;
  }
  return surface->registry->resolve_alias(name);
}

godot_autopilot::util::JsonValue call_handler_impl(const std::string &name,
                                 const godot_autopilot::util::JsonValue &args) {
  if (godot_autopilot::ExportGuard::is_exporting()) {
    return export_blocked_json_result();
  }
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  std::optional<ToolAlias> alias;
  const SurfacePtr surface = acquire_tool_surface();
  if (surface && surface->registry) {
    alias = surface->registry->resolve_alias(name);
  }
  godot_autopilot::util::JsonValue alias_error;
  if (alias && alias->validate_args) {
    alias_error = alias->validate_args(args);
  }
  const bool has_alias_error = alias && !alias_error.IsNull();
  const std::string lookup_name = alias ? alias->canonical : name;
  const godot_autopilot::util::JsonValue call_args =
      alias && !has_alias_error ? apply_alias_args(*alias, args) : args;
  HandlerFn handler;
  if (surface && surface->handlers && surface->meta_handlers) {
    auto it = surface->handlers->find(lookup_name);
    if (it != surface->handlers->end()) {
      handler = it->second;
    } else {
      auto meta_it = surface->meta_handlers->find(lookup_name);
      if (meta_it != surface->meta_handlers->end()) {
        handler = meta_it->second;
      }
    }
  }
  if (has_alias_error) {
    result = std::move(alias_error);
  } else if (handler) {
    try {
      result = handler(call_args);
    } catch (const std::exception &ex) {
      result = godot_autopilot::util::JsonValue(godot_autopilot::util::JsonValue::object_tag);
      result["error"] =
          godot_autopilot::util::JsonValue(dispatch_exception_message(name, ex.what(), call_args));
      record_dispatch_exception(name, call_args, result);
    } catch (...) {
      result = godot_autopilot::util::JsonValue(godot_autopilot::util::JsonValue::object_tag);
      result["error"] = godot_autopilot::util::JsonValue(
          dispatch_exception_message(name, "unexpected C++ exception", call_args));
      record_dispatch_exception(name, call_args, result);
    }
  } else {
    result = godot_autopilot::util::JsonValue(godot_autopilot::util::JsonValue::object_tag);
    result["error"] =
        godot_autopilot::util::JsonValue("domain tool '" + lookup_name +
                       "' not found" + util::received_keys_suffix(args) +
                       " — use search_tools to discover available "
                       "tools");
  }
  if (alias) {
    log_alias_hit(*alias);
    if (has_deferred_marker(result)) {
      result = annotate_alias_result(*alias, std::move(result));
    } else {
      result = apply_alias_result(*alias, std::move(result), args);
    }
  }
  const bool has_error = !spec_detail::verdict_of(result).ok;
  LogSystem::instance().log(LogLevel::Debug, LogCategory::Tools,
      "tool invoke: " + name + " -> " + (has_error ? "error" : "ok"));
  tools::take_queued_wait_ms();
  return result;
}

godot_autopilot::util::JsonValue depth_exceeded_result(const std::string &name) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  result["error"] = godot_autopilot::util::JsonValue(
      "tool invoke depth exceeded (max " +
      std::to_string(tools::kMaxInvokeDepth) + "): '" + name + "'");
  result["code"] = godot_autopilot::util::JsonValue("depth_exceeded");
  result["retryable"] = godot_autopilot::util::JsonValue(false);
  result["tool"] = godot_autopilot::util::JsonValue(name);
  result["depth"] = godot_autopilot::util::JsonValue(tools::kMaxInvokeDepth);
  return result;
}

godot_autopilot::util::JsonValue call_handler_with_context(const std::string &name,
                                         const godot_autopilot::util::JsonValue &args,
                                         const DepthContext &depth_ctx) {
  ScopedDepthContext scope(depth_ctx);
  return call_handler_impl(name, args);
}

int64_t env_int_clamped(const char *name, int64_t fallback, int64_t min_value,
                        int64_t max_value) {
  int64_t value = fallback;
  if (const char *raw = std::getenv(name)) {
    char *end = nullptr;
    const long long parsed = std::strtoll(raw, &end, 10);
    if (end && *end == '\0' && parsed > 0) {
      value = static_cast<int64_t>(parsed);
    }
  }
  if (value < min_value) {
    value = min_value;
  }
  if (value > max_value) {
    value = max_value;
  }
  return value;
}

int64_t dispatch_wait_default_ms() {
  static const int64_t value = env_int_clamped(
      "GODOT_AUTOPILOT_DISPATCH_TIMEOUT_MS", GDA_DISPATCH_WAIT_DEFAULT_MS,
      GDA_DISPATCH_WAIT_MIN_MS, GDA_DISPATCH_WAIT_MAX_MS);
  return value;
}

int64_t dispatch_wait_health_ms() {
  static const int64_t value = env_int_clamped(
      "GODOT_AUTOPILOT_HEALTH_TIMEOUT_MS", GDA_DISPATCH_WAIT_HEALTH_MS,
      GDA_DISPATCH_WAIT_MIN_MS, GDA_DISPATCH_WAIT_MAX_MS);
  return value;
}

godot_autopilot::util::JsonValue internal_error_result(const std::string &name,
                                     const std::string &reason) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  result["error"] =
      godot_autopilot::util::JsonValue("tool '" + name + "' failed: " + reason);
  result["code"] = godot_autopilot::util::JsonValue("internal_error");
  result["retryable"] = godot_autopilot::util::JsonValue(false);
  result["tool"] = godot_autopilot::util::JsonValue(name);
  return result;
}

std::string dispatch_timeout_message(const std::string &name,
                                     int64_t waited_ms, int64_t health_ms,
                                     bool health,
                                     bool cancelled_before_execution) {
  std::string message;
  if (health) {
    message = "editor main thread did not process health probe '" + name +
              "' within " + std::to_string(waited_ms) + " ms";
  } else {
    message = "editor main thread did not process tool '" + name + "' within " +
              std::to_string(waited_ms) + " ms";
  }
  message += " — the editor may be paused, blocked by a modal dialog, "
             "exporting, or busy; ";
  if (cancelled_before_execution) {
    message += "the task was cancelled before execution, so it did not run";
  } else {
    message +=
        "the main thread already picked the call up, so it may still execute";
  }
  message +=
      " (the call is cancelled — the side effect may still land in the "
      "editor, so verify the editor state before issuing it again";
  if (!health) {
    message += "; ping/system_status use a shorter " +
               std::to_string(health_ms) + " ms health budget";
  }
  message += ")";
  return message;
}

void emit_dispatch_timeout_observation(const std::string &name,
                                       int64_t waited_ms,
                                       const CommandQueue::Stats &stats,
                                       int64_t oldest_pending_ms,
                                       int64_t last_drain_age_ms,
                                       bool cancelled) {
  try {
    godot_autopilot::util::JsonValue line(godot_autopilot::util::JsonValue::object_tag);
    line["type"] = godot_autopilot::util::JsonValue("dispatch_timeout");
    line["tool"] = godot_autopilot::util::JsonValue(name);
    line["waited_ms"] = godot_autopilot::util::JsonValue(waited_ms);
    line["queue_depth"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(stats.pending));
    line["oldest_pending_ms"] = godot_autopilot::util::JsonValue(oldest_pending_ms);
    line["last_drain_age_ms"] = godot_autopilot::util::JsonValue(last_drain_age_ms);
    line["cancelled"] = godot_autopilot::util::JsonValue(cancelled);
    LogPersist::instance().write_trace_now(line.Dump());
    LogSystem::instance().log(
        LogLevel::Warning, LogCategory::Transport,
        "dispatch timeout: tool='" + name + "' waited " +
            std::to_string(waited_ms) + "ms queue_depth=" +
            std::to_string(stats.pending) + " oldest_pending_ms=" +
            std::to_string(oldest_pending_ms) + " last_drain_age_ms=" +
            std::to_string(last_drain_age_ms) +
            " cancelled=" + (cancelled ? "true" : "false"));
  } catch (...) {
  }
}

} // namespace

DepthContext capture_depth_context() {
  DepthContext ctx;
  ctx.depth = g_depth;
  const tools::TraceContext trace = tools::capture_trace_context();
  ctx.trace_id = trace.trace_id;
  ctx.span_id = trace.span_id;
  ctx.request_id = trace.request_id;
  return ctx;
}

int current_depth() { return g_depth; }

ScopedDepthContext::ScopedDepthContext(const DepthContext &ctx)
    : saved_depth_(g_depth) {
  g_depth = ctx.depth < 0 ? 1 : ctx.depth + 1;
  tools::TraceContext trace;
  trace.trace_id = ctx.trace_id;
  trace.span_id = ctx.span_id;
  trace.request_id = ctx.request_id;
  trace_scope_.emplace(trace);
}

ScopedDepthContext::~ScopedDepthContext() { g_depth = saved_depth_; }

bool has_deferred_marker(const godot_autopilot::util::JsonValue &result) {
  return job_wait::is_deferred(result);
}

std::optional<std::string> resolve_alias_canonical(const std::string &name) {
  const SurfacePtr surface = acquire_tool_surface();
  if (!surface || !surface->registry) {
    return std::nullopt;
  }
  auto alias = surface->registry->resolve_alias(name);
  if (!alias) {
    return std::nullopt;
  }
  return alias->canonical;
}

std::string dispatch_exception_message(const std::string &name,
                                       const std::string &reason,
                                       const godot_autopilot::util::JsonValue &args) {
  return "internal error in tool '" + name + "': " + reason + " (args: " +
         sanitized_args_preview(args) + ")";
}

godot_autopilot::util::JsonValue queue_unavailable_result(const std::string &name,
                                        const std::string &reason) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  result["error"] = godot_autopilot::util::JsonValue(
      "editor main thread queue unavailable for tool '" + name + "': " +
      reason +
      " — the editor may be shutting down or overloaded; retry after the "
      "editor is responsive");
  result["code"] = godot_autopilot::util::JsonValue("queue_unavailable");
  result["retryable"] = godot_autopilot::util::JsonValue(true);
  return result;
}

godot_autopilot::util::JsonValue queue_unavailable_result(const std::string &name,
                                        const std::string &reason,
                                        const CommandQueue::Stats &stats,
                                        int64_t oldest_pending_ms,
                                        int64_t last_drain_age_ms,
                                        int64_t waited_ms) {
  godot_autopilot::util::JsonValue result = queue_unavailable_result(name, reason);
  result["tool"] = godot_autopilot::util::JsonValue(name);
  result["waited_ms"] = godot_autopilot::util::JsonValue(waited_ms);
  result["queue_depth"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(stats.pending));
  result["queue_capacity"] =
      godot_autopilot::util::JsonValue(static_cast<int64_t>(stats.capacity));
  result["oldest_pending_ms"] = godot_autopilot::util::JsonValue(oldest_pending_ms);
  result["last_drain_age_ms"] = godot_autopilot::util::JsonValue(last_drain_age_ms);
  return result;
}

godot_autopilot::util::JsonValue dispatch_timeout_result(const std::string &name,
                                       int64_t waited_ms,
                                       const CommandQueue::Stats &stats,
                                       int64_t oldest_pending_ms,
                                       int64_t last_drain_age_ms,
                                       bool cancelled_before_execution,
                                       bool health) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  result["error"] = godot_autopilot::util::JsonValue(dispatch_timeout_message(
      name, waited_ms, dispatch_wait_health_ms(), health,
      cancelled_before_execution));
  result["code"] = godot_autopilot::util::JsonValue("main_thread_timeout");
  result["retryable"] = godot_autopilot::util::JsonValue(false);
  result["tool"] = godot_autopilot::util::JsonValue(name);
  result["waited_ms"] = godot_autopilot::util::JsonValue(waited_ms);
  result["queue_depth"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(stats.pending));
  result["oldest_pending_ms"] = godot_autopilot::util::JsonValue(oldest_pending_ms);
  result["last_drain_age_ms"] = godot_autopilot::util::JsonValue(last_drain_age_ms);
  result["cancelled"] = godot_autopilot::util::JsonValue(true);
  result["cancelled_before_execution"] =
      godot_autopilot::util::JsonValue(cancelled_before_execution);
  return result;
}

void replace_handlers(HandlerMap handlers, HandlerMap meta_handlers) {
  SurfacePtr current = acquire_tool_surface();
  auto next = std::make_shared<ToolSurface>();
  if (current) {
    *next = *current;
  }
  next->handlers = std::make_shared<HandlerMap>(std::move(handlers));
  next->meta_handlers = std::make_shared<HandlerMap>(std::move(meta_handlers));
  publish_tool_surface(std::move(next));
}

void clear_handlers() { replace_handlers({}, {}); }

int64_t dispatch_wait_long_blocking_ms() {
  static const int64_t value = env_int_clamped(
      "GODOT_AUTOPILOT_LONG_BLOCKING_TIMEOUT_MS",
      GDA_DISPATCH_WAIT_LONG_BLOCKING_MS, GDA_DISPATCH_WAIT_MIN_MS,
      GDA_DISPATCH_WAIT_MAX_MS);
  return value;
}

int64_t main_thread_wait_budget_ms(uint32_t flags, int64_t default_ms,
                                   int64_t health_ms,
                                   int64_t long_blocking_ms) {
  if ((flags & tool_flags::kLongBlocking) != 0) {
    return long_blocking_ms > 0 ? long_blocking_ms : default_ms;
  }
  if ((flags & tool_flags::kHealthProbe) != 0) {
    return health_ms;
  }
  return default_ms;
}

std::string main_thread_timeout_message(const std::string &label,
                                        int64_t waited_ms,
                                        bool cancelled_before_execution) {
  std::string message = "editor main thread did not process '" + label +
                        "' within " + std::to_string(waited_ms) + " ms";
  message += " — the editor may be paused, blocked by a modal dialog, "
             "exporting, or busy; ";
  if (cancelled_before_execution) {
    message += "the task was cancelled before execution, so it did not run";
  } else {
    message += "the main thread already picked the call up, so it may still "
               "execute";
  }
  message +=
      " (the call is cancelled — the side effect may still land in the "
      "editor, so verify the editor state before issuing it again)";
  return message;
}

godot_autopilot::util::JsonValue main_thread_timeout_result(const std::string &label,
                                          int64_t waited_ms,
                                          bool cancelled_before_execution) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  result["error"] = godot_autopilot::util::JsonValue(
      main_thread_timeout_message(label, waited_ms, cancelled_before_execution));
  result["code"] = godot_autopilot::util::JsonValue("main_thread_timeout");
  result["retryable"] = godot_autopilot::util::JsonValue(false);
  result["target"] = godot_autopilot::util::JsonValue(label);
  result["waited_ms"] = godot_autopilot::util::JsonValue(waited_ms);
  result["cancelled"] = godot_autopilot::util::JsonValue(true);
  result["cancelled_before_execution"] =
      godot_autopilot::util::JsonValue(cancelled_before_execution);
  return result;
}

godot_autopilot::util::JsonValue exec_timeout_result(int64_t timeout_ms,
                                   int64_t execution_time_ms) {
  godot_autopilot::util::JsonValue result(godot_autopilot::util::JsonValue::object_tag);
  result["error"] = godot_autopilot::util::JsonValue("execution timed out after " +
                                   std::to_string(timeout_ms) + " ms");
  result["code"] = godot_autopilot::util::JsonValue("exec_timeout");
  result["retryable"] = godot_autopilot::util::JsonValue(false);
  result["execution_time_ms"] = godot_autopilot::util::JsonValue(execution_time_ms);
  result["timeout_ms"] = godot_autopilot::util::JsonValue(timeout_ms);
  return result;
}

SubmitOutcome submit_with_budget(CommandQueue &queue, const SubmitRequest &request,
                                 std::function<godot_autopilot::util::JsonValue()> fn) {
  SubmitOutcome out;
  const auto started = std::chrono::steady_clock::now();
  const auto elapsed_ms = [started]() {
    return static_cast<int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() - started)
                                    .count());
  };
  if (queue.is_main_thread()) {
    if (queue.is_closed()) {
    out.error = "the command queue is closed";
      const CommandQueue::Stats stats_before = queue.stats();
      out.result = queue_unavailable_result(request.label, out.error, stats_before,
                                            queue.oldest_pending_age_ms(),
                                            queue.last_drain_age_ms(), 0);
      out.waited_ms = elapsed_ms();
      return out;
    }
    try {
      out.result = fn();
    } catch (const std::exception &ex) {
      out.waited_ms = elapsed_ms();
      out.error = std::string("editor main thread task failed: ") + ex.what();
      out.result = internal_error_result(request.label, ex.what());
      return out;
    } catch (...) {
      out.waited_ms = elapsed_ms();
      out.error = "editor main thread task failed: unexpected C++ exception";
      out.result = internal_error_result(request.label, "unexpected C++ exception");
      return out;
    }
    out.waited_ms = elapsed_ms();
    if (request.check_inline_budget && request.budget_ms > 0 &&
        out.waited_ms > request.budget_ms) {
      out.timed_out = true;
      out.error = "editor main thread inline task '" + request.label + "' exceeded its " +
                  std::to_string(request.budget_ms) + " ms budget after " +
                  std::to_string(out.waited_ms) +
                  " ms; the task already ran to completion and could not be preempted";
      out.result = main_thread_timeout_result(request.label, out.waited_ms, false);
      return out;
    }
    out.ok = true;
    return out;
  }
  CommandQueue::TrackedSubmission<godot_autopilot::util::JsonValue> submission;
  try {
    const CommandQueue::Stats stats_before = queue.stats();
    if (stats_before.capacity > 0 && stats_before.pending >= stats_before.capacity) {
      out.error = "the command queue is full";
      out.result = queue_unavailable_result(request.label, out.error, stats_before,
                                             queue.oldest_pending_age_ms(),
                                             queue.last_drain_age_ms(), 0);
      return out;
    }
    if (queue.is_closed()) {
      out.error = "the command queue is closed";
      out.result = queue_unavailable_result(request.label, out.error, stats_before,
                                             queue.oldest_pending_age_ms(),
                                             queue.last_drain_age_ms(), 0);
      return out;
    }
    submission = queue.submit_tracked(std::move(fn));
  } catch (const std::exception &ex) {
    out.error = ex.what();
    out.result = queue_unavailable_result(request.label, out.error);
    return out;
  } catch (...) {
    out.error = "unknown queue failure";
    out.result = queue_unavailable_result(request.label, out.error);
    return out;
  }
  const int64_t budget_ms = request.budget_ms > 0 ? request.budget_ms : 1;
  std::future_status status = std::future_status::timeout;
  try {
    status = submission.future.wait_for(std::chrono::milliseconds(budget_ms));
  } catch (const std::exception &ex) {
    out.error = ex.what();
    out.result = queue_unavailable_result(request.label, out.error);
    return out;
  } catch (...) {
    out.error = "unknown queue failure";
    out.result = queue_unavailable_result(request.label, out.error);
    return out;
  }
  if (status == std::future_status::ready) {
    out.waited_ms = elapsed_ms();
    try {
      out.result = submission.future.get();
      out.ok = true;
      return out;
    } catch (const CommandQueue::Rejected &ex) {
      out.error = ex.what();
      out.result = queue_unavailable_result(request.label, out.error, queue.stats(),
                                             queue.oldest_pending_age_ms(),
                                             queue.last_drain_age_ms(), out.waited_ms);
      return out;
    } catch (const std::exception &ex) {
      out.error = ex.what();
      out.result = internal_error_result(request.label, ex.what());
      return out;
    } catch (...) {
      out.error = "unexpected C++ exception";
      out.result = internal_error_result(request.label, "unexpected C++ exception");
      return out;
    }
  }
  bool cancelled = false;
  CommandQueue::Stats stats;
  int64_t oldest_pending_ms = -1;
  int64_t last_drain_age_ms = -1;
  try {
    cancelled = queue.cancel(submission.id);
    oldest_pending_ms = queue.oldest_pending_age_ms();
    last_drain_age_ms = queue.last_drain_age_ms();
    stats = queue.stats();
  } catch (...) {
    cancelled = false;
  }
  const int64_t elapsed = elapsed_ms();
  out.waited_ms = elapsed < budget_ms ? elapsed : budget_ms;
  out.timed_out = true;
  out.cancelled = cancelled;
  out.error = main_thread_timeout_message(request.label, out.waited_ms, cancelled);
  if (request.tool_error_result) {
    emit_dispatch_timeout_observation(request.label, out.waited_ms, stats,
                                       oldest_pending_ms, last_drain_age_ms,
                                       cancelled);
    out.result = dispatch_timeout_result(request.label, out.waited_ms, stats,
                                          oldest_pending_ms, last_drain_age_ms,
                                          cancelled,
                                          (request.flags & tool_flags::kHealthProbe) != 0);
  } else {
    out.result = main_thread_timeout_result(request.label, out.waited_ms, cancelled);
  }
  return out;
}

godot_autopilot::util::JsonValue resolve_deferred_wait(const std::string &name,
                                      godot_autopilot::util::JsonValue result) {
  std::string deferred_trace_key;
  const bool has_deferred_trace =
      spec_detail::deferred_key_of(result, &deferred_trace_key);
  const std::string task_id = job_wait::task_id_of(result);
  if (task_id.empty()) {
    if (!result.IsObject()) {
      godot_autopilot::util::JsonValue wrapped(godot_autopilot::util::JsonValue::object_tag);
      wrapped["result"] = std::move(result);
      result = std::move(wrapped);
    }
    return result;
  }
  const std::optional<gda::control::TaskRecord> record =
      job_wait::get(task_id);
  const std::string kind = record.has_value() ? record->kind : std::string();
  const int64_t timeout =
      job_wait::timeout_of(result, GDA_DEFAULT_TIMEOUT_MS);
  godot_autopilot::util::JsonValue awaited(
      godot_autopilot::util::JsonValue::object_tag);
  if (kind == "game") {
    const std::optional<int64_t> job_id = job_wait::game_id_of(task_id);
    awaited = job_id.has_value()
                  ? runtime_ops::wait_game_job(*job_id, timeout)
                  : godot_autopilot::util::JsonValue(
                        "invalid game job id");
  } else if (kind == "pending") {
    const int64_t request_id = job_wait::request_id_of(result);
    awaited = runtime_ops::wait_pending_response(request_id, timeout);
    const bool is_capture_tool =
        name == "capture_game_viewport" || name == "capture_editor_viewport";
    if (is_capture_tool) {
      awaited = runtime_ops::finalize_capture_response(awaited, result);
    }
  } else {
    godot_autopilot::util::JsonValue wait_ctx =
        record.has_value() ? godot_autopilot::util::JsonValue::Parse(record->detail)
                           : godot_autopilot::util::JsonValue(
                                 godot_autopilot::util::JsonValue::object_tag);
    if (!wait_ctx.IsObject()) {
      wait_ctx = godot_autopilot::util::JsonValue(
          godot_autopilot::util::JsonValue::object_tag);
    }
    const godot_autopilot::util::JsonValue *id_p = wait_ctx.Find("id");
    const int64_t id = (id_p && id_p->IsInt()) ? id_p->GetInt() : 0;
    const domain_hooks::DeferredWaitHook *hook =
        domain_hooks::deferred_wait(kind);
    if (hook != nullptr) {
      awaited = (*hook)(wait_ctx, timeout);
    } else {
      awaited["error"] = godot_autopilot::util::JsonValue(
          "unknown deferred wait kind: " + kind);
      awaited["code"] = godot_autopilot::util::JsonValue("internal_error");
      awaited["retryable"] = godot_autopilot::util::JsonValue(false);
    }
  }
  if (!awaited.IsObject()) {
    godot_autopilot::util::JsonValue wrapped(godot_autopilot::util::JsonValue::object_tag);
    wrapped["result"] = std::move(awaited);
    awaited = std::move(wrapped);
  }
  job_wait::finish(task_id, awaited);
  result = std::move(awaited);
  if (has_deferred_trace) {
    spec_detail::finish_deferred_trace(deferred_trace_key, result);
  }
  if (auto alias = resolve_tool_alias(name)) {
    result = apply_alias_result(*alias, std::move(result));
  }
  return result;
}

godot_autopilot::util::JsonValue call_handler(const std::string &name,
                            const godot_autopilot::util::JsonValue &args,
                            const DepthContext &depth_ctx) {
  if (depth_ctx.depth >= tools::kMaxInvokeDepth) {
    return depth_exceeded_result(name);
  }
  if (godot_autopilot::ExportGuard::is_exporting()) {
    return export_blocked_json_result();
  }
  if (!godot_autopilot::runtime_ops::has_editor_queue()) {
    return queue_unavailable_result(
        name, "the plugin has not attached the editor main thread queue yet "
              "(startup) or has already detached it (shutdown)");
  }
  if (get_editor_queue().is_main_thread()) {
    return call_handler_with_context(name, args, depth_ctx);
  }
  CommandQueue &queue = get_editor_queue();
  uint32_t flags = tool_flags::kNone;
  const SurfacePtr surface = acquire_tool_surface();
  if (surface && surface->registry) {
    if (auto tool = surface->registry->find_any(name)) {
      flags = tool->tool_flags();
    } else if (auto alias = surface->registry->resolve_alias(name)) {
      if (auto tool = surface->registry->find_any(alias->canonical)) {
        flags = tool->tool_flags();
      }
    }
  }
  SubmitRequest request;
  request.label = name;
  request.flags = flags;
  request.budget_ms = main_thread_wait_budget_ms(
      flags, dispatch_wait_default_ms(), dispatch_wait_health_ms(),
      dispatch_wait_long_blocking_ms());
  request.tool_error_result = true;
  const auto submit_time = std::chrono::steady_clock::now();
  SubmitOutcome outcome = submit_with_budget(
      queue, request,
      [name, args, submit_time, depth_ctx] {
        const int64_t waited_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - submit_time)
                .count();
        tools::set_queued_wait_ms(waited_ms);
        return call_handler_with_context(name, args, depth_ctx);
      });
  return std::move(outcome.result);
}

godot_autopilot::util::ToolOutcome call_handler_outcome(
    const std::string &name, const godot_autopilot::util::JsonValue &args,
    const DepthContext &depth_ctx) {
  return godot_autopilot::util::ToolOutcome::from_json(
      call_handler(name, args, depth_ctx));
}

godot_autopilot::util::JsonValue export_blocked_json_result() {
  godot_autopilot::util::JsonValue body(godot_autopilot::util::JsonValue::object_tag);
  body["error"] = godot_autopilot::util::JsonValue(export_blocked_error_text());
  body["code"] = godot_autopilot::util::JsonValue("export_in_progress");
  body["retryable"] = godot_autopilot::util::JsonValue(true);
  return body;
}

std::string export_blocked_error_text() {
  return "editor is exporting; retry after export completes";
}

} // namespace dispatch
} // namespace godot_autopilot
