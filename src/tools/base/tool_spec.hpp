#ifndef GODOT_AUTOPILOT_TOOL_SPEC_HPP
#define GODOT_AUTOPILOT_TOOL_SPEC_HPP

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <stdexcept>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "util/json_value.hpp"
#include "util/tool_outcome.hpp"
#include "tools/base/job_wait.hpp"
#include <core/command_queue.hpp>
#include <core/observability/log_persist.hpp>
#include <core/observability/log_system.hpp>
#include <core/observability/trace_recorder.hpp>
#include "core/observability/monitor.hpp"
#include "core/observability/sanitize_policy.hpp"
#include <tools/base/runtime_ops.hpp>
#include <tools/base/schema_builder.hpp>
#include <tools/base/confirmation.hpp>
#include <tools/base/tool_lifecycle.hpp>
#include <tools/base/tool_args.hpp>
#include <tools/base/tool_base.hpp>
#include <tools/base/tool_invoke.hpp>

namespace godot_autopilot {

using ParamSpec = schema::ParamDef;

namespace tool_flags {
constexpr uint32_t kNone = 0;
constexpr uint32_t kMeta = 1u << 0;
constexpr uint32_t kDynamic = 1u << 1;
constexpr uint32_t kMutating = 1u << 2;
constexpr uint32_t kObserve = 1u << 3;
constexpr uint32_t kCaptureImage = 1u << 4;
constexpr uint32_t kSceneTarget = 1u << 5;
constexpr uint32_t kUndoable = 1u << 6;
constexpr uint32_t kHealthProbe = 1u << 7;
constexpr uint32_t kLongBlocking = 1u << 8;
} // namespace tool_flags

struct ToolAlias {
  std::string name;
  std::string canonical;
  std::function<godot_autopilot::util::JsonValue(const godot_autopilot::util::JsonValue &)> adapt_args;
  std::function<godot_autopilot::util::JsonValue(const godot_autopilot::util::JsonValue &)> project_result;
  std::string deprecated_since;
  std::string removal_version;
  std::function<godot_autopilot::util::JsonValue(const godot_autopilot::util::JsonValue &)> validate_args;
  std::function<godot_autopilot::util::JsonValue(const godot_autopilot::util::JsonValue &, const godot_autopilot::util::JsonValue &)>
      project_result_with_args;
};

enum class ToolRisk { kNone, kLow, kHigh };

inline ToolRisk risk_of(SideEffect effect) {
  if (confirmation::required_for(effect)) {
    return ToolRisk::kHigh;
  }
  return effect == SideEffect::None ? ToolRisk::kNone : ToolRisk::kLow;
}

struct ToolSpec {
  class Builder;

  static Builder builder();

  std::string name;
  std::string description;
  std::string category;
  std::vector<std::string> tags;
  SideEffect side_effect = SideEffect::None;
  uint32_t flags = tool_flags::kNone;
  std::vector<ParamSpec> params;
  std::function<godot_autopilot::util::JsonValue(const godot_autopilot::util::JsonValue &)> handler;
  godot_autopilot::util::JsonValue raw_schema;
  std::vector<ToolAlias> aliases;
  std::vector<std::string> examples;
  ToolRisk risk = ToolRisk::kNone;
};

class ToolSpec::Builder {
public:
  Builder &name(std::string value) {
    spec_.name = std::move(value);
    return *this;
  }

  Builder &desc(std::string value) {
    spec_.description = std::move(value);
    return *this;
  }

  Builder &category(std::string value) {
    spec_.category = std::move(value);
    return *this;
  }

  Builder &tags(std::initializer_list<const char *> values) {
    spec_.tags.assign(values.begin(), values.end());
    return *this;
  }

  Builder &tags(std::vector<std::string> values) {
    spec_.tags = std::move(values);
    return *this;
  }

  Builder &side_effect(SideEffect value) {
    spec_.side_effect = value;
    return *this;
  }

  Builder &params(std::vector<ParamSpec> values) {
    spec_.params = std::move(values);
    return *this;
  }

  Builder &params(std::initializer_list<ParamSpec> values) {
    spec_.params.assign(values.begin(), values.end());
    return *this;
  }

  Builder &handler(std::function<godot_autopilot::util::JsonValue(const godot_autopilot::util::JsonValue &)> value) {
    spec_.handler = std::move(value);
    return *this;
  }

  Builder &raw_schema(godot_autopilot::util::JsonValue value) {
    spec_.raw_schema = std::move(value);
    return *this;
  }

  Builder &aliases(std::vector<ToolAlias> values) {
    spec_.aliases = std::move(values);
    return *this;
  }

  Builder &aliases(std::initializer_list<ToolAlias> values) {
    spec_.aliases.assign(values.begin(), values.end());
    return *this;
  }

  Builder &examples(std::initializer_list<const char *> values) {
    spec_.examples.assign(values.begin(), values.end());
    return *this;
  }

  Builder &examples(std::vector<std::string> values) {
    spec_.examples = std::move(values);
    return *this;
  }

  Builder &flags(uint32_t value) {
    constexpr uint32_t kAllowed = tool_flags::kMeta | tool_flags::kDynamic |
                                  tool_flags::kObserve | tool_flags::kCaptureImage |
                                  tool_flags::kSceneTarget | tool_flags::kHealthProbe |
                                  tool_flags::kLongBlocking;
    if ((value & ~kAllowed) != 0) {
      throw std::invalid_argument("ToolSpec::Builder flags contain derived bits");
    }
    explicit_flags_ = value;
    return *this;
  }

  Builder &risk(ToolRisk value) {
    risk_ = value;
    has_risk_ = true;
    return *this;
  }

  ToolSpec build() const {
    ToolSpec result = spec_;
    const bool mutating = result.side_effect != SideEffect::None;
    const bool undoable = result.side_effect == SideEffect::WritesScene;
    uint32_t derived = mutating ? tool_flags::kMutating : tool_flags::kNone;
    if (undoable) {
      derived |= tool_flags::kUndoable;
    }
    result.flags = explicit_flags_ | derived;
    const ToolRisk derived_risk = risk_of(result.side_effect);
    if (has_risk_ && risk_ != derived_risk) {
      throw std::invalid_argument("ToolSpec::Builder risk disagrees with side_effect");
    }
    result.risk = derived_risk;
    return result;
  }

private:
  ToolSpec spec_;
  uint32_t explicit_flags_ = tool_flags::kNone;
  ToolRisk risk_ = ToolRisk::kNone;
  bool has_risk_ = false;
};

inline ToolSpec::Builder ToolSpec::builder() { return Builder(); }

namespace spec_detail {

constexpr int64_t kSlowToolMs = 2000;
constexpr std::size_t kArgsDetailMax = 512;
constexpr std::size_t kErrDetailMax = 256;

inline std::string string_field(const godot_autopilot::util::JsonValue &object,
                                 const char *key) {
  const godot_autopilot::util::JsonValue *value = object.Find(key);
  if (value == nullptr || !value->IsString()) {
    return std::string();
  }
  return value->GetString();
}

inline bool bool_field(const godot_autopilot::util::JsonValue &object, const char *key) {
  const godot_autopilot::util::JsonValue *value = object.Find(key);
  return value != nullptr && value->IsBool() && value->GetBool();
}

struct ToolVerdict {
  bool ok = true;
  std::string error_code;
};

inline ToolVerdict verdict_of(const godot_autopilot::util::JsonValue &result) {
  ToolVerdict verdict;
  if (!result.IsObject()) {
    return verdict;
  }
  const godot_autopilot::util::JsonValue *structured = result.Find("structured_error");
  const std::string structured_code =
      structured != nullptr && structured->IsObject()
          ? string_field(*structured, "code")
          : std::string();
  if (result.Find("error") != nullptr) {
    const std::string top_code = string_field(result, "code");
    verdict.error_code = !top_code.empty()
                             ? top_code
                             : (!structured_code.empty() ? structured_code
                                                         : std::string("error"));
  } else if (!structured_code.empty()) {
    verdict.error_code = structured_code;
  } else if (bool_field(result, "runtime_error")) {
    verdict.error_code = "runtime_error";
  }
  verdict.ok = !godot_autopilot::util::is_error(result);
  return verdict;
}
inline std::string truncated_text(const std::string &text, std::size_t max) {
  if (text.size() <= max) {
    return text;
  }
  return text.substr(0, max) + " (truncated)";
}

struct ImageHit {
  std::string base64;
  std::string kind;
  int width = 0;
  int height = 0;
};

inline void append_image_hit(std::vector<ImageHit> &hits,
                             const godot_autopilot::util::JsonValue &scope, const char *key,
                             const char *kind) {
  const godot_autopilot::util::JsonValue *value = scope.Find(key);
  if (!value || !value->IsString()) {
    return;
  }
  ImageHit hit;
  hit.base64 = value->GetString();
  hit.kind = kind;
  if (const godot_autopilot::util::JsonValue *width = scope.Find("width");
      width && width->IsInt()) {
    hit.width = static_cast<int>(width->GetInt());
  }
  if (const godot_autopilot::util::JsonValue *height = scope.Find("height");
      height && height->IsInt()) {
    hit.height = static_cast<int>(height->GetInt());
  }
  hits.push_back(std::move(hit));
}

inline std::vector<ImageHit> collect_trace_images(const godot_autopilot::util::JsonValue &result) {
  std::vector<ImageHit> hits;
  const godot_autopilot::util::JsonValue *scopes[3] = {nullptr, nullptr, nullptr};
  if (result.IsObject()) {
    scopes[0] = &result;
    if (const godot_autopilot::util::JsonValue *inner = result.Find("result");
        inner && inner->IsObject()) {
      scopes[1] = inner;
    }
    if (const godot_autopilot::util::JsonValue *inner = result.Find("data");
        inner && inner->IsObject()) {
      scopes[2] = inner;
    }
  }
  for (const godot_autopilot::util::JsonValue *scope : scopes) {
    if (!scope) {
      continue;
    }
    if (const godot_autopilot::util::JsonValue *format = scope->Find("format");
        format && format->IsString() && format->GetString() == "png") {
      append_image_hit(hits, *scope, "data", "cap");
    }
    append_image_hit(hits, *scope, "diff_image_data", "diff");
  }
  return hits;
}

struct DeferredTrace {
  TraceEvent event;
};

constexpr std::size_t kDeferredTraceCap = 256;

inline std::mutex &deferred_trace_mutex() {
  static std::mutex mutex;
  return mutex;
}

inline std::unordered_map<std::string, DeferredTrace> &deferred_traces() {
  static std::unordered_map<std::string, DeferredTrace> traces;
  return traces;
}

inline std::vector<std::string> &deferred_trace_order() {
  static std::vector<std::string> order;
  return order;
}

inline bool deferred_key_of(const godot_autopilot::util::JsonValue &result, std::string *key) {
  if (!result.IsObject()) {
    return false;
  }
  const std::string task_id = job_wait::task_id_of(result);
  if (task_id.empty()) {
    return false;
  }
  *key = "job:" + task_id;
  return true;
}

inline void stash_deferred_trace(const std::string &key, DeferredTrace record) {
  std::lock_guard<std::mutex> lock(deferred_trace_mutex());
  std::unordered_map<std::string, DeferredTrace> &traces = deferred_traces();
  std::vector<std::string> &order = deferred_trace_order();
  if (traces.find(key) == traces.end()) {
    while (traces.size() >= kDeferredTraceCap && !order.empty()) {
      traces.erase(order.front());
      order.erase(order.begin());
    }
    order.push_back(key);
  }
  traces[key] = std::move(record);
}

inline bool take_deferred_trace(const std::string &key, DeferredTrace *record) {
  std::lock_guard<std::mutex> lock(deferred_trace_mutex());
  std::unordered_map<std::string, DeferredTrace> &traces = deferred_traces();
  auto it = traces.find(key);
  if (it == traces.end()) {
    return false;
  }
  *record = std::move(it->second);
  traces.erase(it);
  std::vector<std::string> &order = deferred_trace_order();
  order.erase(std::remove(order.begin(), order.end(), key), order.end());
  return true;
}

inline std::string error_text_of(const godot_autopilot::util::JsonValue &result) {
  if (const godot_autopilot::util::JsonValue *error = result.Find("error");
      error != nullptr && error->IsString()) {
    return truncated_text(error->GetString(), kErrDetailMax);
  }
  if (const godot_autopilot::util::JsonValue *details = result.Find("error_details");
      details != nullptr && details->IsString()) {
    return truncated_text(details->GetString(), kErrDetailMax);
  }
  return std::string();
}

inline void emit_tool_call(TraceEvent event, int64_t duration_ms,
                           const std::string &error_text,
                           const std::string &image_detail, bool retryable) {
  const bool slow = duration_ms > kSlowToolMs;
  std::string detail = "trace=" + event.trace_id + " span=" + event.span_id +
                       " parent=" + event.parent_span + " depth=" +
                       std::to_string(event.depth) + " queue=" +
                       std::to_string(event.queue_wait_ms) + "ms dur=" +
                       std::to_string(duration_ms) + "ms auth=ok err=" +
                       error_text + " args=" +
                       truncated_text(event.args_digest, kArgsDetailMax);
  if (slow) {
    detail += " slow_tool=true";
  }
  if (retryable) {
    detail += " retryable=true";
  }
  detail += image_detail;
  const LogLevel level =
      (!event.ok || slow) ? LogLevel::Warning : LogLevel::Debug;
  const std::string summary = "tool invoke " + event.name + " -> " +
                              (event.ok ? "ok " : "error ") +
                              std::to_string(duration_ms) + "ms";
  monitor::tool_call(std::move(event), level, summary, detail);
}

inline bool finish_deferred_trace(const std::string &key,
                                  const godot_autopilot::util::JsonValue &final_result) {
  DeferredTrace record;
  if (!take_deferred_trace(key, &record)) {
    return false;
  }
  const ToolVerdict verdict = verdict_of(final_result);
  record.event.ok = verdict.ok;
  record.event.error_code = verdict.error_code;
  record.event.wall_end_ms = TraceRecorder::wall_now_ms();
  const int64_t duration_ms =
      record.event.wall_end_ms - record.event.wall_start_ms;
  record.event.duration_ms = duration_ms;
  record.event.result_size = static_cast<int64_t>(final_result.Dump().size());
  const std::string error_text =
      verdict.ok ? std::string() : error_text_of(final_result);
  emit_tool_call(std::move(record.event), duration_ms, error_text, std::string(),
                 bool_field(final_result, "retryable"));
  return true;
}

struct ArgRules {
  std::unordered_set<std::string> allowed;
  std::unordered_map<std::string, std::vector<std::string>> enums;
  bool strict_unknown = false;
};

inline ArgRules make_arg_rules(const godot_autopilot::util::JsonValue &schema,
                               const std::vector<ParamSpec> &params) {
  ArgRules rules;
  rules.allowed.insert("confirm");
  rules.allowed.insert("_meta");
  for (const ParamSpec &param : params) {
    rules.allowed.insert(param.name);
  }
  rules.strict_unknown = !params.empty();
  if (!schema.IsObject()) {
    return rules;
  }
  const godot_autopilot::util::JsonValue *properties = schema.Find("properties");
  if (properties == nullptr || !properties->IsObject()) {
    return rules;
  }
  if (properties->Size() > 0) {
    rules.strict_unknown = true;
  }
  for (const auto &entry : properties->GetObject()) {
    rules.allowed.insert(entry.first);
    const godot_autopilot::util::JsonValue *values = entry.second.Find("enum");
    if (values == nullptr || !values->IsArray()) {
      continue;
    }
    std::vector<std::string> choices;
    for (const godot_autopilot::util::JsonValue &value : values->GetArray()) {
      if (value.IsString()) {
        choices.push_back(value.GetString());
      }
    }
    if (!choices.empty()) {
      rules.enums[entry.first] = std::move(choices);
    }
  }
  return rules;
}

inline godot_autopilot::util::JsonValue validate_arguments(
    const godot_autopilot::util::JsonValue &args,
    const std::vector<ParamSpec> &params, const ArgRules &rules) {
  if (!args.IsObject()) {
    return godot_autopilot::util::ToolOutcome::failure(
               godot_autopilot::util::ErrorCode::invalid_type,
               "tool arguments must be an object")
        .payload;
  }
  std::string definition_error;
  if (!schema::validate_param_defs(params, definition_error)) {
    godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
    error["error"] = godot_autopilot::util::JsonValue(definition_error);
    error["code"] = godot_autopilot::util::JsonValue("invalid_tool_definition");
    error["retryable"] = godot_autopilot::util::JsonValue(false);
    return error;
  }
  try {
    Args declared(args, params);
    declared.validate_declared();
    if (rules.strict_unknown) {
      for (const auto &entry : args.GetObject()) {
        const std::string &name = entry.first;
        if (rules.allowed.find(name) == rules.allowed.end()) {
          throw ToolArgError("unknown parameter: " + name,
                             godot_autopilot::util::ErrorCode::unknown_parameter);
        }
      }
    }
    for (const auto &choice : rules.enums) {
      const godot_autopilot::util::JsonValue *value = args.Find(choice.first);
      if (value == nullptr || value->IsNull()) {
        continue;
      }
      if (!value->IsString()) {
        throw ToolArgError("invalid parameter: " + choice.first +
                               " must be a string",
                           godot_autopilot::util::ErrorCode::invalid_type);
      }
      bool found = false;
      for (const std::string &allowed : choice.second) {
        if (allowed == value->GetString()) {
          found = true;
          break;
        }
      }
      if (!found) {
        std::string expected;
        for (const std::string &allowed : choice.second) {
          if (!expected.empty()) expected += "|";
          expected += allowed;
        }
        throw ToolArgError("invalid parameter: " + choice.first +
                               " must be one of " + expected,
                           godot_autopilot::util::ErrorCode::invalid_type);
      }
    }
  } catch (const ToolArgError &ex) {
    return godot_autopilot::util::ToolOutcome::failure(ex.code(), ex.what()).payload;
  }
  return godot_autopilot::util::JsonValue(godot_autopilot::util::JsonValue::object_tag);
}

inline godot_autopilot::util::JsonValue validate_dynamic_args(
    const godot_autopilot::util::JsonValue &args,
    const std::vector<ParamSpec> &params) {
  return validate_arguments(
      args, params,
      make_arg_rules(godot_autopilot::util::JsonValue(godot_autopilot::util::JsonValue::object_tag),
                     params));
}

} // namespace spec_detail

namespace pipeline {

godot_autopilot::util::JsonValue run_post(const ToolSpec &spec, const godot_autopilot::util::JsonValue &args,
                        godot_autopilot::util::JsonValue result);

} // namespace pipeline

class SpecTool : public ToolBase, public ISideEffect {
public:
  explicit SpecTool(ToolSpec spec);

  const ToolMeta &meta() const override;
  godot_autopilot::util::JsonValue execute(const godot_autopilot::util::JsonValue &args) override;
  godot_autopilot::util::JsonValue input_schema() const override;
  SideEffect side_effects() const override;
  uint32_t tool_flags() const override;
  const ToolSpec &spec() const;

private:
  ToolSpec spec_;
  ToolMeta meta_;
  spec_detail::ArgRules arg_rules_;
  godot_autopilot::util::JsonValue schema_;
};

inline SpecTool::SpecTool(ToolSpec spec) : spec_(std::move(spec)) {
  schema_ = spec_.raw_schema.IsObject() ? spec_.raw_schema
                                        : schema::build_schema(spec_.params);
  arg_rules_ = spec_detail::make_arg_rules(schema_, spec_.params);
  meta_ = ToolMeta{spec_.name, spec_.description, spec_.category, spec_.tags};
}

inline const ToolMeta &SpecTool::meta() const { return meta_; }

inline godot_autopilot::util::JsonValue SpecTool::execute(const godot_autopilot::util::JsonValue &args) {
  const int64_t wall_start = TraceRecorder::wall_now_ms();
  const auto steady_start = std::chrono::steady_clock::now();
  const std::string parent_span = tools::current_span_id();
  std::string trace_id = tools::current_trace_id();
  if (trace_id.empty()) {
    trace_id = TraceRecorder::new_trace_id();
  }
  const std::string span_id = TraceRecorder::new_span_id();
  tools::SpanGuard span_guard(trace_id, span_id);
  const int64_t queue_wait = tools::take_queued_wait_ms();
  const std::string thread = tools::invoke_thread_label();
  const int depth = tools::invoke_depth();
  const SanitizeResult sanitized =
      TraceRecorder::sanitize_args(args.Dump(), sanitize_policy::enabled());
  if (confirmation::required(spec_.name, spec_.side_effect, args)) {
    return risk::ack_required(spec_.name, spec_.side_effect, args);
  }
  godot_autopilot::util::JsonValue call_args = args;
  bool declares_confirm = false;
  for (const ParamSpec &param : spec_.params) {
    if (param.name == "confirm") {
      declares_confirm = true;
      break;
    }
  }
  if (!declares_confirm && call_args.IsObject() &&
      call_args.Find("confirm") != nullptr) {
    call_args.GetObject().erase("confirm");
  }
  const godot_autopilot::util::JsonValue validation =
      spec_detail::validate_arguments(call_args, spec_.params, arg_rules_);
  if (validation.Find("error") != nullptr) {
    return validation;
  }
  godot_autopilot::util::JsonValue result = spec_.handler(call_args);
  result = pipeline::run_post(spec_, call_args, std::move(result));
  const int64_t duration_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - steady_start)
          .count();
  const spec_detail::ToolVerdict verdict = spec_detail::verdict_of(result);
  const bool ok = verdict.ok;
  const std::string &error_code = verdict.error_code;
  const std::string err_text =
      ok ? std::string() : spec_detail::error_text_of(result);
  const bool retryable = spec_detail::bool_field(result, "retryable");
  TraceEvent event;
  event.trace_id = trace_id;
  event.span_id = span_id;
  event.parent_span = parent_span;
  event.session_id = LogPersist::instance().session_id();
  event.tool = spec_.name;
  event.category = spec_.category;
  event.flags = spec_.flags;
  event.side_effect = static_cast<int>(spec_.side_effect);
  event.depth = depth;
  event.thread = thread;
  event.queue_wait_ms = queue_wait;
  event.duration_ms = duration_ms;
  event.wall_start_ms = wall_start;
  event.wall_end_ms = TraceRecorder::wall_now_ms();
  event.auth = "ok";
  event.ok = ok;
  event.error_code = error_code;
  event.args_digest = sanitized.text;
  event.args_truncated = sanitized.truncated;
  const int64_t serialize_start_ns = TraceRecorder::monotonic_now_ns();
  const std::string result_dump = result.Dump();
  event.serialize_ms =
      (TraceRecorder::monotonic_now_ns() - serialize_start_ns) / 1000000;
  event.result_size = static_cast<int64_t>(result_dump.size());
  event.result_hash = TraceRecorder::fnv1a_hex(result_dump);
  event.args_hash = TraceRecorder::fnv1a_hex(sanitized.text);
  event.dispatch_wait_ms = queue_wait;
  event.exec_ms = duration_ms;
  event.confirm = confirmation::provided(args);
  const std::vector<spec_detail::ImageHit> images =
      spec_detail::collect_trace_images(result);
  std::string image_detail;
  for (const spec_detail::ImageHit &image : images) {
    const std::string image_hash = TraceRecorder::fnv1a_hex(image.base64);
    const int64_t image_bytes = static_cast<int64_t>(image.base64.size());
    const std::string image_ref = LogPersist::instance().store_trace_image(
        span_id, image.kind, image.base64);
    event.image_bytes = image_bytes;
    event.image_hash = image_hash;
    event.image_width = image.width;
    event.image_height = image.height;
    if (!image_ref.empty()) {
      event.image_ref = image_ref;
      image_detail += " image=" + image_ref;
    } else {
      image_detail += " image=" + image_hash;
    }
    image_detail += " img_bytes=" + std::to_string(image_bytes);
  }
  event.name = spec_.name;
  event.request_id = monitor::current_request_id();
  event.thread_id = TraceRecorder::current_thread_id();
  event.monotonic_ns = TraceRecorder::monotonic_now_ns();
  std::string deferred_key;
  if (spec_detail::deferred_key_of(result, &deferred_key)) {
    spec_detail::DeferredTrace deferred;
    deferred.event = std::move(event);
    spec_detail::stash_deferred_trace(deferred_key, std::move(deferred));
    return result;
  }
  spec_detail::emit_tool_call(std::move(event), duration_ms, err_text,
                              image_detail, retryable);
  return result;
}

inline godot_autopilot::util::JsonValue SpecTool::input_schema() const { return schema_; }

inline SideEffect SpecTool::side_effects() const { return spec_.side_effect; }

inline uint32_t SpecTool::tool_flags() const { return spec_.flags; }

inline const ToolSpec &SpecTool::spec() const { return spec_; }

inline godot_autopilot::util::JsonValue apply_alias_args(const ToolAlias &alias,
                                       const godot_autopilot::util::JsonValue &args) {
  godot_autopilot::util::JsonValue adapted = alias.adapt_args ? alias.adapt_args(args) : args;
  if (args.IsObject() && adapted.IsObject()) {
    const godot_autopilot::util::JsonValue *confirm = args.Find("confirm");
    if (confirm != nullptr && adapted.Find("confirm") == nullptr) {
      adapted["confirm"] = *confirm;
    }
  }
  return adapted;
}

inline godot_autopilot::util::JsonValue annotate_alias_result(const ToolAlias &alias,
                                            godot_autopilot::util::JsonValue result) {
  if (!result.IsObject()) {
    godot_autopilot::util::JsonValue wrapped(godot_autopilot::util::JsonValue::object_tag);
    wrapped["result"] = std::move(result);
    result = std::move(wrapped);
  }
  result["deprecated_alias"] = godot_autopilot::util::JsonValue(alias.name);
  result["canonical_name"] = godot_autopilot::util::JsonValue(alias.canonical);
  if (!alias.removal_version.empty()) {
    result["alias_removal_version"] = godot_autopilot::util::JsonValue(alias.removal_version);
  }
  if (!alias.deprecated_since.empty()) {
    result["deprecated_since"] = godot_autopilot::util::JsonValue(alias.deprecated_since);
  }
  return result;
}

inline godot_autopilot::util::JsonValue apply_alias_result(const ToolAlias &alias,
                                         godot_autopilot::util::JsonValue result) {
  if (alias.project_result) {
    result = alias.project_result(result);
  }
  return annotate_alias_result(alias, std::move(result));
}

inline godot_autopilot::util::JsonValue apply_alias_result(const ToolAlias &alias,
                                         godot_autopilot::util::JsonValue result,
                                         const godot_autopilot::util::JsonValue &args) {
  if (alias.project_result_with_args) {
    result = alias.project_result_with_args(result, args);
  } else if (alias.project_result) {
    result = alias.project_result(result);
  }
  return annotate_alias_result(alias, std::move(result));
}

inline ToolSpec with_aliases(ToolSpec spec, std::vector<ToolAlias> aliases) {
  spec.aliases = std::move(aliases);
  return spec;
}

inline std::unique_ptr<ToolBase> make_spec_tool(ToolSpec spec) {
  return std::make_unique<SpecTool>(std::move(spec));
}

} // namespace godot_autopilot

#endif