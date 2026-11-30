#include "tools/base/code_exec_ops.hpp"
#include "tools/base/batch_verdict.hpp"
#include "core/command_queue.hpp"
#include "core/config.hpp"
#include "core/export_guard.hpp"
#include "core/observability/log_system.hpp"
#include "core/resource_registry.hpp"
#include "tools/domains/debugger/debugger_ops.hpp"
#include "tools/base/dispatch.hpp"
#include "tools/base/runtime_ops.hpp"
#include "tools/base/tool_invoke.hpp"
#include "util/error_util.hpp"
#include "util/gdscript_wrap.hpp"
#include "util/input_guards.hpp"
#include "util/variant_json.hpp"
#include <cctype>
#include <chrono>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <godot_cpp/classes/editor_interface.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/gd_script.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/undo_redo.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>
#include <sstream>
#include <string>
#ifdef GetObject
#undef GetObject
#endif

using namespace godot_autopilot;

namespace {

constexpr int CODE_EXEC_DEFAULT_TIMEOUT_MS = 5000;
static_assert(GDA_CODE_EXEC_MAX_TIMEOUT_MS <=
                      static_cast<int64_t>(std::numeric_limits<int>::max()) &&
                  GDA_DISPATCH_WAIT_MAX_MS <=
                      static_cast<int64_t>(std::numeric_limits<int>::max()),
              "the code_execute timeout ceiling must stay inside int range");

struct UndoHistorySnapshot {
  godot::UndoRedo *history = nullptr;
  uint64_t version_before = 0;
  bool export_blocked = false;
};

struct TempNodeGuard {
  godot::Node *&node;

  explicit TempNodeGuard(godot::Node *&n) : node(n) {}

  ~TempNodeGuard() { cleanup(); }

  void cleanup() {
    if (node == nullptr)
      return;
    if (node->get_parent()) {
      node->get_parent()->remove_child(node);
    }
    memdelete(node);
    node = nullptr;
  }
};

godot_autopilot::util::JsonValue extract_structured_error(const std::string &err_text) {
  godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);

  std::string line = err_text.substr(0, err_text.find('\n'));
  if (line.empty())
    return out;

  size_t sep = line.find(" - ");
  std::string head = (sep == std::string::npos) ? line : line.substr(0, sep);
  std::string message = (sep == std::string::npos) ? "" : line.substr(sep + 3);

  for (size_t i = head.size(); i > 0; --i) {
    size_t colon = i - 1;
    if (head[colon] != ':' || colon == 0)
      continue;
    char before = head[colon - 1];
    if (std::isdigit(static_cast<unsigned char>(before)))
      continue;
    if (i >= head.size() || !std::isdigit(static_cast<unsigned char>(head[i])))
      continue;
    size_t num_end = i;
    while (num_end < head.size() &&
           std::isdigit(static_cast<unsigned char>(head[num_end]))) {
      ++num_end;
    }
    size_t file_start = colon;
    while (file_start > 0 && head[file_start - 1] != ' ' &&
           head[file_start - 1] != '\t' && head[file_start - 1] != '[' &&
           head[file_start - 1] != ']') {
      --file_start;
    }
    out["file"] = godot_autopilot::util::JsonValue(head.substr(file_start, colon - file_start));
    out["line"] = godot_autopilot::util::JsonValue(
        static_cast<int64_t>(std::stoi(head.substr(i, num_end - i))));
    break;
  }

  if (!message.empty()) {
    out["message"] = godot_autopilot::util::JsonValue(message);
  }
  return out;
}

struct ExecContext {
  std::string source_code;
  std::string func_name;
  int timeout_ms = CODE_EXEC_DEFAULT_TIMEOUT_MS;
  bool auto_owner = true;
  std::chrono::steady_clock::time_point start_time;
  bool has_func_def = false;
  std::string wrapped;
  int wrap_offset = 5;
  godot::Ref<godot::GDScript> script;
  godot::Node *scene_root_for_leak = nullptr;
  int child_count_before = 0;
  godot::Variant result;
  std::string new_error_text;
  std::string new_output_text;
  bool temp_added = false;
  int auto_owner_set = 0;
  bool timed_out = false;
  int64_t execution_time_ms = 0;
};

int64_t count_lines(const std::string &text) {
  int64_t lines = 0;
  for (char current : text) {
    if (current == '\n') {
      ++lines;
    }
  }
  return lines;
}

int64_t elapsed_ms_since(
    const std::chrono::steady_clock::time_point &start) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now() - start)
      .count();
}

bool is_timeout_sentinel(const godot::Variant &value) {
  if (value.get_type() != godot::Variant::STRING) {
    return false;
  }
  return gdscript_wrap::is_timeout_sentinel_text(
      util::to_std(value.operator godot::String()));
}

bool check_source_safety(ExecContext &ctx, std::string &error_out) {
  ctx.has_func_def =
      gdscript_wrap::has_top_level_func_def(ctx.source_code);

  {
    std::istringstream stream(ctx.source_code);
    std::string line;
    while (std::getline(stream, line)) {
      size_t pos = line.find_first_not_of(" \t");
      if (pos == std::string::npos || line[pos] == '#')
        continue;
      if (pos + 1 < line.size() && line[pos] == '/' && line[pos + 1] == '/')
        continue;
      if (line.find("close_scene(") != std::string::npos ||
          line.find("close_scene (") != std::string::npos) {
        error_out =
            "calling EditorInterface.close_scene() from code_execute is unsafe "
            "(it destroys the executing node and crashes the editor) — use the "
            "close_editor_scene tool instead";
        return false;
      }
    }
  }
  return true;
}

bool build_wrapped_source(ExecContext &ctx, std::string &error_out) {
  godot::Time *time = godot::Time::get_singleton();
  if (time == nullptr) {
    error_out =
        "Time singleton unavailable; cannot compute the execution deadline";
    return false;
  }
  const int64_t deadline_ms =
      static_cast<int64_t>(time->get_ticks_msec()) + ctx.timeout_ms;
  const std::string check = gdscript_wrap::deadline_check_line();
  if (ctx.has_func_def) {

    std::string cleaned = gdscript_wrap::strip_extends_lines(ctx.source_code);
    gdscript_wrap::DeadlineTransform transform =
        gdscript_wrap::inject_deadline_checks(cleaned);
    if (!transform.ok) {
      error_out = transform.error;
      return false;
    }
    cleaned = transform.source;
    const int64_t lines_before_entry =
        static_cast<int64_t>(gdscript_wrap::split_lines(cleaned).size());
    cleaned = gdscript_wrap::insert_entry_check(cleaned, ctx.func_name, check);
    const int64_t entry_inserted =
        static_cast<int64_t>(gdscript_wrap::split_lines(cleaned).size()) -
        lines_before_entry;
    const std::string header =
        "@tool\nextends Node\n\nvar SceneRoot := "
        "EditorInterface.get_edited_scene_root()\n\n" +
        gdscript_wrap::deadline_declaration(deadline_ms) + "\n" +
        gdscript_wrap::timeout_sentinel_declaration() + "\n\n";
    ctx.wrapped = header + cleaned + "\n";

    if (!gdscript_wrap::defines_function_named(cleaned, ctx.func_name)) {
      ctx.wrapped += "func " + ctx.func_name + "():\n    " + check + "\n";
    }
    ctx.wrap_offset =
        static_cast<int>(count_lines(header) + entry_inserted);
  } else {
    gdscript_wrap::DeadlineTransform transform =
        gdscript_wrap::inject_deadline_checks(ctx.source_code);
    if (!transform.ok) {
      error_out = transform.error;
      return false;
    }
    const std::string inject =
        gdscript_wrap::deadline_declaration(deadline_ms) + "\n" +
        gdscript_wrap::timeout_sentinel_declaration() + "\n" +
        "var SceneRoot := EditorInterface.get_edited_scene_root()";
    gdscript_wrap::WrapResult wrap = gdscript_wrap::wrap_bare_body(
        transform.source, ctx.func_name, inject, false);
    if (!wrap.ok) {
      error_out = wrap.error;
      return false;
    }
    ctx.wrapped =
        gdscript_wrap::insert_entry_check(wrap.wrapped, ctx.func_name, check);
    const std::string header = "@tool\nextends Node\n\n" + inject + "\n" +
                               "func " + ctx.func_name + "():\n";
    ctx.wrap_offset = static_cast<int>(count_lines(header) + 1);
  }
  return true;
}

bool compile_and_map_errors(ExecContext &ctx, std::string &error_out) {
  ctx.script.instantiate();
  if (ctx.script.is_null()) {
    error_out = "failed to create GDScript instance";
    return false;
  }

  ctx.script->set_source_code(godot::String::utf8(ctx.wrapped.c_str()));

  size_t compile_log_before = godot_autopilot::debugger_ops::capture_log_count();
  godot::Error parse_err = ctx.script->reload();
  if (parse_err != godot::OK) {
    int code = static_cast<int>(parse_err);
    std::string err_name = "ERR_UNKNOWN";
    if (code == 43)
      err_name = "ERR_PARSE_ERROR";
    std::string message = gdscript_wrap::compose_compile_failure_message(
        "GDScript compilation failed: " + err_name +
            " (code " + std::to_string(code) + ")",
        godot_autopilot::debugger_ops::capture_new_error_text(
            compile_log_before),
        ctx.wrapped,
        [&](const std::string &captured) {
          return gdscript_wrap::truncate_capture_text(
                     gdscript_wrap::map_error_line_numbers(
                         captured, ctx.wrap_offset)) +
                 "\nerror lines above were mapped from the generated wrapper "
                 "script";
        });
    error_out = message;
    return false;
  }
  return true;
}

bool run_with_timeout(ExecContext &ctx, std::string &error_out) {
  size_t log_before = godot_autopilot::debugger_ops::capture_log_count();

  ctx.child_count_before = 0;
  ctx.scene_root_for_leak = nullptr;
  {
    auto *editor_for_leak = godot::EditorInterface::get_singleton();
    if (editor_for_leak) {
      ctx.scene_root_for_leak = editor_for_leak->get_edited_scene_root();
    }
  }
  if (ctx.scene_root_for_leak) {
    ctx.child_count_before = ctx.scene_root_for_leak->get_child_count();
  }

  {
    godot::Node *temp_node = nullptr;
    TempNodeGuard temp_guard(temp_node);

    temp_node = memnew(godot::Node);
    temp_node->set_script(godot::Variant(ctx.script));

    godot::Node *parent_node = nullptr;
    {
      auto *engine = godot::Engine::get_singleton();
      auto *main_loop = engine ? engine->get_main_loop() : nullptr;
      auto *tree = godot::Object::cast_to<godot::SceneTree>(main_loop);
      if (tree) {
        parent_node = godot::Object::cast_to<godot::Node>(tree->get_root());
      }
    }
    if (!parent_node) {
      auto *editor = godot::EditorInterface::get_singleton();
      parent_node = editor ? editor->get_edited_scene_root() : nullptr;
    }
    if (parent_node) {
      parent_node->add_child(temp_node);
      ctx.temp_added = true;
    }

    godot::StringName fn_name(ctx.func_name.c_str());
    if (!temp_node->has_method(fn_name)) {
      error_out =
          "function not found in compiled script: " + ctx.func_name;
      return false;
    }

    bool timeout_hit = false;
    auto check_time = [&]() {
      auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now() - ctx.start_time)
                         .count();
      if (elapsed >= ctx.timeout_ms)
        timeout_hit = true;
    };

    check_time();
    if (timeout_hit) {
      ctx.timed_out = true;
      ctx.execution_time_ms = elapsed_ms_since(ctx.start_time);
      error_out = "execution timed out after " +
                  std::to_string(ctx.timeout_ms) + " ms";
      return false;
    }

    ctx.result = temp_node->call(fn_name);
    ctx.new_error_text =
        godot_autopilot::debugger_ops::capture_new_error_text(log_before);
    ctx.new_output_text =
        godot_autopilot::debugger_ops::capture_new_output_text(log_before);
    ctx.execution_time_ms = elapsed_ms_since(ctx.start_time);
    if (is_timeout_sentinel(ctx.result) ||
        ctx.execution_time_ms >= ctx.timeout_ms) {
      ctx.timed_out = true;
      error_out = "execution timed out after " +
                  std::to_string(ctx.timeout_ms) + " ms";
      return false;
    }
  }
  return true;
}

void reconcile_leaked_children(ExecContext &ctx) {
  ctx.auto_owner_set = 0;
  if (ctx.scene_root_for_leak) {
    int child_count_after = ctx.scene_root_for_leak->get_child_count();
    if (child_count_after > ctx.child_count_before) {
      if (ctx.auto_owner) {
        std::function<void(godot::Node *)> set_owner_recursive =
            [&](godot::Node *parent) {
              for (int i = 0; i < parent->get_child_count(); ++i) {
                godot::Node *child = parent->get_child(i);
                if (child->get_owner() == nullptr) {
                  child->set_owner(ctx.scene_root_for_leak);
                  ++ctx.auto_owner_set;
                }
                set_owner_recursive(child);
              }
            };
        for (int i = 0; i < ctx.scene_root_for_leak->get_child_count(); ++i) {
          set_owner_recursive(ctx.scene_root_for_leak->get_child(i));
        }
      } else {
        auto children = ctx.scene_root_for_leak->get_children();
        for (int i = children.size() - 1; i >= 0; i--) {
          auto *child = godot::Object::cast_to<godot::Node>(children[i]);
          if (child && child->get_owner() == nullptr) {
            ctx.scene_root_for_leak->remove_child(child);
            memdelete(child);
          }
        }
      }
    }
  }
}

godot_autopilot::util::JsonValue build_exec_result(ExecContext &ctx) {
  auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now() - ctx.start_time)
                     .count();

  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);

  if (ctx.result.get_type() == godot::Variant::OBJECT) {
    godot::Object *obj = ctx.result.operator godot::Object *();
    godot::Resource *res_obj = godot::Object::cast_to<godot::Resource>(obj);
    if (res_obj) {
      godot::Ref<godot::Resource> res(res_obj);
      godot_autopilot::resource_registry::register_resource(res, "");
      godot_autopilot::util::JsonValue reg(godot_autopilot::util::JsonValue::object_tag);
      reg["object_id"] =
          godot_autopilot::util::JsonValue(static_cast<int64_t>(res->get_instance_id()));
      reg["object_id_str"] = godot_autopilot::util::JsonValue(
          std::to_string(static_cast<int64_t>(res->get_instance_id())));
      reg["class"] = godot_autopilot::util::JsonValue(util::to_std(res->get_class()));
      reg["path"] = godot_autopilot::util::JsonValue(util::to_std(res->get_path()));
      r["registered_resource"] = std::move(reg);
    }
  }

  r["result"] = godot_autopilot::VariantJson::serialize(ctx.result);
  r["execution_time_ms"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(elapsed));
  r["auto_owner_set"] =
      godot_autopilot::util::JsonValue(static_cast<int64_t>(ctx.auto_owner_set));
  r["wrapped_source"] = godot_autopilot::util::JsonValue(ctx.wrapped);
  if (!ctx.new_output_text.empty()) {
    r["output"] = godot_autopilot::util::JsonValue(
        gdscript_wrap::truncate_capture_text(ctx.new_output_text));
  }
  if (!ctx.new_error_text.empty()) {
    r["runtime_error"] = godot_autopilot::util::JsonValue(true);
    std::string error_details =
        gdscript_wrap::truncate_capture_text(ctx.new_error_text);
    if (ctx.new_error_text.find("Node not found") != std::string::npos) {
      error_details += gdscript_wrap::NODE_NOT_FOUND_HINT;
    }
    r["error_details"] = godot_autopilot::util::JsonValue(error_details);
    godot_autopilot::util::JsonValue structured = extract_structured_error(ctx.new_error_text);
    if (structured.IsObject() && !structured.Empty()) {
      structured["code"] = godot_autopilot::util::JsonValue("tool_error");
      r["structured_error"] = std::move(structured);
    }
    r["error"] = godot_autopilot::util::JsonValue(error_details);
    r["code"] = godot_autopilot::util::JsonValue("tool_error");
  }
  if (!ctx.temp_added) {
    r["note"] = godot_autopilot::util::JsonValue("temporary node was not added to any scene tree "
                               "— get_tree() will be null");
  }
  return r;
}

} // namespace

namespace godot_autopilot {
namespace code_exec_ops {

int max_timeout_ms() {
  const int64_t budget = dispatch::dispatch_wait_long_blocking_ms();
  const int64_t ceiling = budget < GDA_CODE_EXEC_MAX_TIMEOUT_MS
                               ? budget
                               : GDA_CODE_EXEC_MAX_TIMEOUT_MS;
  return static_cast<int>(ceiling);
}

int32_t batch_resolve_history_id(int32_t object_history_id,
                                 bool has_target_object) {
  if (has_target_object &&
      object_history_id != static_cast<int32_t>(
                               godot::EditorUndoRedoManager::INVALID_HISTORY)) {
    return object_history_id;
  }
  return static_cast<int32_t>(godot::EditorUndoRedoManager::GLOBAL_HISTORY);
}

BatchRollbackReport batch_rollback_report(int64_t actions_created,
                                          int64_t undoable_successes,
                                          int64_t rolled_back) {
  BatchRollbackReport report;
  report.expected_actions =
      std::max<int64_t>(0, std::max(actions_created, undoable_successes));
  report.partial = rolled_back < report.expected_actions;
  return report;
}

void batch_undo_snapshot(godot::UndoRedo *&history, uint64_t &version_before,
                         std::string &error) {
  history = nullptr;
  version_before = 0;
  error.clear();
  if (!runtime_ops::has_editor_queue()) {
    error = "editor command queue is unavailable";
    return;
  }
  const tools::TraceContext ctx = tools::capture_trace_context();
  auto state = std::make_shared<UndoHistorySnapshot>();
  dispatch::BoundedWaitOutcome outcome =
      dispatch::run_bounded_on_main_thread(
          get_editor_queue(), "batch_execute undo snapshot", state,
          [state, ctx](UndoHistorySnapshot &snapshot) {
            tools::ScopedTraceContext restore(ctx);
            if (ExportGuard::is_exporting()) {
              snapshot.export_blocked = true;
              return;
            }
            auto *editor = godot::EditorInterface::get_singleton();
            auto *manager = editor ? editor->get_editor_undo_redo() : nullptr;
            if (manager == nullptr)
              return;
            godot::Node *root = editor->get_edited_scene_root();
            const int32_t object_history =
                root != nullptr
                    ? manager->get_object_history_id(root)
                    : static_cast<int32_t>(
                          godot::EditorUndoRedoManager::INVALID_HISTORY);
            const int32_t history_id =
                batch_resolve_history_id(object_history, root != nullptr);
            snapshot.history = manager->get_history_undo_redo(history_id);
            if (snapshot.history)
              snapshot.version_before = snapshot.history->get_version();
          },
          GDA_DISPATCH_WAIT_DEFAULT_MS);
  if (!outcome.ok) {
    error = outcome.error;
    return;
  }
  if (state->export_blocked) {
    error = dispatch::export_blocked_error_text();
    return;
  }
  history = state->history;
  version_before = state->version_before;
}

bool batch_rollback_undo(godot::UndoRedo *history, uint64_t version_before,
                         BatchUndoRollback &rollback) {
  rollback = BatchUndoRollback();
  if (history == nullptr || !runtime_ops::has_editor_queue()) {
    return false;
  }
  const tools::TraceContext ctx = tools::capture_trace_context();
  auto state = std::make_shared<BatchUndoRollback>();
  dispatch::BoundedWaitOutcome outcome =
      dispatch::run_bounded_on_main_thread(
          get_editor_queue(), "batch_execute undo rollback", state,
          [state, history, version_before, ctx](BatchUndoRollback &result) {
            tools::ScopedTraceContext restore(ctx);
            if (ExportGuard::is_exporting()) {
              return;
            }
            result.actions_created =
                static_cast<int64_t>(history->get_version() - version_before);
            for (int64_t undo_index = 0;
                 undo_index < result.actions_created; ++undo_index) {
              if (!history->has_undo() || !history->undo())
                break;
              ++result.rolled_back;
            }
          },
          GDA_DISPATCH_WAIT_DEFAULT_MS);
  if (!outcome.ok) {
    return false;
  }
  rollback.actions_created = state->actions_created;
  rollback.rolled_back = state->rolled_back;
  return true;
}

godot_autopilot::util::JsonValue handle_batch_execute(const godot_autopilot::util::JsonValue &args) {
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "batch_execute called");
  if (ExportGuard::is_exporting()) {
    return dispatch::export_blocked_json_result();
  }

  auto *ops = args.Find("operations");
  if (!ops || !ops->IsArray()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] =
        godot_autopilot::util::JsonValue("missing required parameter: operations (array)");
    return e;
  }
  constexpr size_t BATCH_MAX_OPERATIONS = 256;
  if (ops->GetArray().size() > BATCH_MAX_OPERATIONS)
    return util::error_json("operations exceeds maximum of 256 items");

  bool stop_on_error = true;
  auto *stop = args.Find("stop_on_error");
  if (stop && !stop->IsBool())
    return util::error_json("stop_on_error must be a boolean");
  if (stop)
    stop_on_error = stop->GetBool();

  bool rollback_on_error = false;
  auto *rollback = args.Find("rollback_on_error");
  if (rollback && !rollback->IsBool())
    return util::error_json("rollback_on_error must be a boolean");
  if (rollback)
    rollback_on_error = rollback->GetBool();

  bool await_async = false;
  auto *await_async_p = args.Find("await_async");
  if (await_async_p && !await_async_p->IsBool())
    return util::error_json("await_async must be a boolean");
  if (await_async_p)
    await_async = await_async_p->GetBool();

  const bool can_wait_off_main_thread =
      runtime_ops::has_editor_queue() &&
      !get_editor_queue().is_main_thread();

  godot::UndoRedo *history = nullptr;
  uint64_t version_before = 0;
  std::string rollback_skipped_reason;
  if (stop_on_error && rollback_on_error) {
    if (!runtime_ops::has_editor_queue()) {
      rollback_skipped_reason = "editor command queue is unavailable";
    } else {
      std::string snapshot_error;
      batch_undo_snapshot(history, version_before, snapshot_error);
      if (snapshot_error == dispatch::export_blocked_error_text()) {
        return dispatch::export_blocked_json_result();
      }
      if (!snapshot_error.empty())
        rollback_skipped_reason = snapshot_error;
      else if (history == nullptr)
        rollback_skipped_reason = "undo history is unavailable";
    }
  }

  godot_autopilot::util::JsonValue results(godot_autopilot::util::JsonValue::array_tag);
  int succeeded = 0;
  int failed = 0;
  int pending_count = 0;
  bool stopped = false;
  size_t stopped_after = 0;
  int64_t undoable_successes = 0;
  auto note_undoable = [&](const godot_autopilot::util::JsonValue &value) {
    const godot_autopilot::util::JsonValue *undoable = value.Find("undoable");
    if (undoable != nullptr && undoable->IsBool() && undoable->GetBool())
      ++undoable_successes;
  };

  const auto &arr = ops->GetArray();
  std::vector<godot_autopilot::util::JsonValue> payloads;
  std::vector<bool> op_ok;
  payloads.reserve(arr.size());
  op_ok.reserve(arr.size());
  auto push_payload = [&](const godot_autopilot::util::JsonValue &item) {
    const auto *st = item.Find("status");
    const bool ok =
        st != nullptr && st->IsString() && st->GetString() == "ok";
    op_ok.push_back(ok);
    const godot_autopilot::util::JsonValue *v = nullptr;
    if (ok) {
      v = item.Find("data");
      if (v == nullptr)
        v = item.Find("result");
    } else {
      v = item.Find("error");
      if (v == nullptr)
        v = item.Find("result");
    }
    if (v != nullptr) {
      if (ok && v->IsObject() && v->Size() == 1u) {
        if (const godot_autopilot::util::JsonValue *unwrapped = v->Find("result")) {
          payloads.push_back(*unwrapped);
          return;
        }
        if (const godot_autopilot::util::JsonValue *unwrapped = v->Find("data")) {
          payloads.push_back(*unwrapped);
          return;
        }
      }
      payloads.push_back(*v);
    } else
      payloads.push_back(godot_autopilot::util::JsonValue());
  };
  std::function<bool(godot_autopilot::util::JsonValue &, size_t, std::string &)> resolve_refs =
      [&](godot_autopilot::util::JsonValue &node, size_t cur, std::string &error_out) -> bool {
    if (node.IsString()) {
      const std::string s = node.GetString();
      if (s == "$prev") {
        if (cur == 0) {
          error_out = "unresolvable reference '$prev': no previous operation";
          return false;
        }
        node = payloads[cur - 1];
        return true;
      }
      const std::string kPrefix = "$steps[";
      if (s.compare(0, kPrefix.size(), kPrefix) == 0) {
        const std::string kResultSuffix = "].result";
        const std::string kErrorSuffix = "].error";
        const std::string kDataSuffix = "].data";
        int kind = 0;
        std::string middle;
        if (s.size() > kPrefix.size() + kResultSuffix.size() &&
            s.compare(s.size() - kResultSuffix.size(), kResultSuffix.size(),
                      kResultSuffix) == 0) {
          kind = 1;
          middle = s.substr(kPrefix.size(),
                            s.size() - kPrefix.size() - kResultSuffix.size());
        } else if (s.size() > kPrefix.size() + kErrorSuffix.size() &&
                   s.compare(s.size() - kErrorSuffix.size(),
                             kErrorSuffix.size(), kErrorSuffix) == 0) {
          kind = 2;
          middle = s.substr(kPrefix.size(),
                            s.size() - kPrefix.size() - kErrorSuffix.size());
        } else if (s.size() > kPrefix.size() + kDataSuffix.size() &&
                   s.compare(s.size() - kDataSuffix.size(),
                             kDataSuffix.size(), kDataSuffix) == 0) {
          kind = 3;
          middle = s.substr(kPrefix.size(),
                            s.size() - kPrefix.size() - kDataSuffix.size());
        } else {
          return true;
        }
        int64_t parsed = 0;
        const bool valid = util::parse_signed_decimal_int64(middle, parsed);
        const long long n = static_cast<long long>(parsed);
        if (!valid || n < 0 ||
            n >= static_cast<long long>(arr.size())) {
          error_out =
              "unresolvable reference '" + s + "': index out of range";
          return false;
        }
        if (n >= static_cast<long long>(cur)) {
          error_out = "unresolvable reference '" + s +
                      "': forward reference (operation " + middle +
                      " has not executed yet)";
          return false;
        }
        const size_t idx = static_cast<size_t>(n);
        if ((kind == 1 || kind == 3) && !op_ok[idx]) {
          error_out = "unresolvable reference '" + s +
                      "': wrong status (operation " + middle +
                      " did not succeed)";
          return false;
        }
        if (kind == 2 && op_ok[idx]) {
          error_out = "unresolvable reference '" + s +
                      "': wrong status (operation " + middle +
                      " did not fail)";
          return false;
        }
        node = payloads[idx];
        return true;
      }
      return true;
    }
    if (node.IsObject()) {
      for (auto &kv : node.GetObject()) {
        if (!resolve_refs(kv.second, cur, error_out))
          return false;
      }
      return true;
    }
    if (node.IsArray()) {
      for (auto &el : node.GetArray()) {
        if (!resolve_refs(el, cur, error_out))
          return false;
      }
      return true;
    }
    return true;
  };
  for (size_t i = 0; i < arr.size(); ++i) {
    godot_autopilot::util::JsonValue result_item(godot_autopilot::util::JsonValue::object_tag);
    result_item["index"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(i));
    if (ExportGuard::is_exporting()) {
      result_item["status"] = godot_autopilot::util::JsonValue("error");
      result_item["error"] =
          godot_autopilot::util::JsonValue(dispatch::export_blocked_error_text());
      result_item["code"] = godot_autopilot::util::JsonValue("export_in_progress");
      push_payload(result_item);
      results.PushBack(std::move(result_item));
      ++failed;
      if (stop_on_error) {
        stopped = true;
        stopped_after = i + 1;
        break;
      }
      continue;
    }

    const auto &op = arr[i];
    if (!op.IsObject()) {
      result_item["status"] = godot_autopilot::util::JsonValue("error");
      result_item["error"] = godot_autopilot::util::JsonValue("operation is not an object");
      push_payload(result_item);
      results.PushBack(std::move(result_item));
      ++failed;
      if (stop_on_error) {
        stopped = true;
        stopped_after = i + 1;
        break;
      }
      continue;
    }

    auto *tool = op.Find("tool");
    if (!tool || !tool->IsString()) {
      result_item["status"] = godot_autopilot::util::JsonValue("error");
      result_item["error"] = godot_autopilot::util::JsonValue("missing required field: tool");
      push_payload(result_item);
      results.PushBack(std::move(result_item));
      ++failed;
      if (stop_on_error) {
        stopped = true;
        stopped_after = i + 1;
        break;
      }
      continue;
    }

    std::string tool_name = tool->GetString();
    result_item["tool"] = godot_autopilot::util::JsonValue(tool_name);

    godot_autopilot::util::JsonValue tool_args(godot_autopilot::util::JsonValue::object_tag);
    if (auto *a = op.Find("args")) {
      if (!a->IsObject()) {
        result_item["status"] = godot_autopilot::util::JsonValue("error");
        result_item["error"] = godot_autopilot::util::JsonValue("operation args must be an object");
        push_payload(result_item);
        results.PushBack(std::move(result_item));
        ++failed;
        if (stop_on_error) {
          stopped = true;
          stopped_after = i + 1;
          break;
        }
        continue;
      }
      tool_args = *a;
    }

    {
      std::string ref_error;
      if (!resolve_refs(tool_args, i, ref_error)) {
        std::string reference;
        const std::size_t quote_begin = ref_error.find('\'');
        const std::size_t quote_end =
            quote_begin == std::string::npos
                ? std::string::npos
                : ref_error.find('\'', quote_begin + 1);
        if (quote_end != std::string::npos) {
          reference =
              ref_error.substr(quote_begin + 1, quote_end - quote_begin - 1);
        }
        LogSystem::instance().log_detailed(
            LogLevel::Warning, LogCategory::Tools,
            "batch_execute step " + std::to_string(i) + " reference error",
            "step=" + std::to_string(i) + " tool=" + tool_name +
                " variable=" + reference + " err=" + ref_error);
        result_item["status"] = godot_autopilot::util::JsonValue("error");
        result_item["error"] = godot_autopilot::util::JsonValue(ref_error);
        push_payload(result_item);
        results.PushBack(std::move(result_item));
        ++failed;
        if (stop_on_error) {
          stopped = true;
          stopped_after = i + 1;
          break;
        }
        continue;
      }
    }

    godot_autopilot::util::JsonValue handler_result = dispatch::call_handler(
        tool_name, tool_args, dispatch::capture_depth_context());

    int64_t pending_id = 0;
    const bool has_pending_marker =
        runtime_ops::payload_is_pending(handler_result, &pending_id);
    int64_t job_id = 0;
    const bool is_game_job =
        runtime_ops::payload_is_game_job(handler_result, &job_id);
    const bool is_deferred_wait = handler_result.Find("__gda_wait") != nullptr;
    if (is_game_job || is_deferred_wait || has_pending_marker) {
      if (!await_async && (is_game_job || has_pending_marker)) {
        result_item["status"] = godot_autopilot::util::JsonValue("error");
        result_item["error"] = godot_autopilot::util::JsonValue(
            "async game op '" + tool_name +
            "' is not awaited by batch_execute (await_async=false) — call it "
            "via call_tool to receive the response, or set await_async=true to "
            "wait inside the batch");
        std::string discard_detail;
        runtime_ops::discard_pending(pending_id, discard_detail);
        result_item["detail"] = godot_autopilot::util::JsonValue(discard_detail);
        push_payload(result_item);
        results.PushBack(std::move(result_item));
        ++failed;
        if (stop_on_error) {
          stopped = true;
          stopped_after = i + 1;
          break;
        }
        continue;
      }
      if (!can_wait_off_main_thread) {
        std::string discard_detail;
        if (has_pending_marker || is_game_job)
          runtime_ops::discard_pending(pending_id, discard_detail);
        result_item["status"] = godot_autopilot::util::JsonValue("error");
        result_item["error"] = godot_autopilot::util::JsonValue(
            "await_async cannot wait on the editor main thread — invoke "
            "batch_execute directly (not through call_tool) so the wait runs "
            "on the transport thread");
        result_item["detail"] = godot_autopilot::util::JsonValue(discard_detail);
        if (is_deferred_wait) {
          const godot_autopilot::util::JsonValue released = dispatch::resolve_deferred_wait(
              tool_name, std::move(handler_result));
          if (released.Find("error") != nullptr)
            result_item["detail"] = godot_autopilot::util::JsonValue(released.Dump());
        }
        push_payload(result_item);
        results.PushBack(std::move(result_item));
        ++failed;
        if (stop_on_error) {
          stopped = true;
          stopped_after = i + 1;
          break;
        }
        continue;
      }
      int64_t wait_ms = GDA_DEFAULT_TIMEOUT_MS;
      if (auto *timeout_p = handler_result.Find("timeout_ms");
          timeout_p && timeout_p->IsInt() && timeout_p->GetInt() > 0)
        wait_ms = timeout_p->GetInt();
      godot_autopilot::util::JsonValue awaited;
      if (is_game_job || is_deferred_wait) {
        awaited = dispatch::resolve_deferred_wait(tool_name,
                                                  std::move(handler_result));
      } else {
        awaited = runtime_ops::wait_pending_response(pending_id, wait_ms);
        if (!awaited.Contains("error") &&
            (tool_name == "capture_game_viewport" ||
             awaited.IsObject() && awaited.Contains("path")))
          awaited = runtime_ops::finalize_capture_response(awaited,
                                                           handler_result);
      }
      const bool awaited_error =
          awaited.IsObject() && !batch_detail::op_succeeded(awaited);
      result_item["status"] = godot_autopilot::util::JsonValue(awaited_error ? "error" : "ok");
      if (awaited_error) {
        if (auto *awaited_err = awaited.Find("error");
            awaited_err && awaited_err->IsString())
          result_item["error"] = *awaited_err;
      }
      result_item["data"] = awaited;
      result_item["result"] = std::move(awaited);
      push_payload(result_item);
      results.PushBack(std::move(result_item));
      if (awaited_error) {
        ++failed;
        if (stop_on_error) {
          stopped = true;
          stopped_after = i + 1;
          break;
        }
      } else {
        note_undoable(awaited);
        ++succeeded;
      }
      continue;
    }

    const bool handler_failed = !batch_detail::op_succeeded(handler_result);
    if (handler_failed) {
      const godot_autopilot::util::JsonValue *err = handler_result.Find("error");
      const godot_autopilot::util::JsonValue fallback_error(godot_autopilot::util::JsonValue(
          err != nullptr && err->IsString()
              ? err->GetString()
              : std::string("tool returned a structured or runtime error")));
      const godot_autopilot::util::JsonValue &error_value = (err != nullptr && err->IsString()) ? *err : fallback_error;
      result_item["status"] = godot_autopilot::util::JsonValue("error");
      result_item["error"] = error_value;
      godot_autopilot::util::JsonValue error_body(godot_autopilot::util::JsonValue::object_tag);
      error_body["error"] = error_value;
      result_item["result"] = std::move(error_body);
      push_payload(result_item);
      results.PushBack(std::move(result_item));
      ++failed;
      if (stop_on_error) {
        stopped = true;
        stopped_after = i + 1;
        break;
      }
    } else {
      note_undoable(handler_result);
      result_item["status"] = godot_autopilot::util::JsonValue("ok");
      result_item["data"] = handler_result;
      result_item["result"] = std::move(handler_result);
      push_payload(result_item);
      results.PushBack(std::move(result_item));
      ++succeeded;
    }
  }

  godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
  r["results"] = std::move(results);
  int64_t executed = succeeded + failed + pending_count;
  int64_t skipped = static_cast<int64_t>(arr.size()) - executed;
  r["total"] = godot_autopilot::util::JsonValue(executed);
  r["succeeded"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(succeeded));
  r["failed"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(failed));
  r["pending"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(pending_count));
  r["skipped"] = godot_autopilot::util::JsonValue(skipped);
  if (stopped) {
    r["note"] =
        godot_autopilot::util::JsonValue("stopped at operation " + std::to_string(stopped_after) +
                       "/" + std::to_string(arr.size()) +
                       " (stop_on_error=true); " + std::to_string(skipped) +
                       " remaining operations were not executed. Set "
                       "stop_on_error=false to run all operations.");
    bool rollback_done = false;
    if (history && runtime_ops::has_editor_queue()) {
      BatchUndoRollback rollback;
      if (batch_rollback_undo(history, version_before, rollback)) {
        const BatchRollbackReport report = batch_rollback_report(
            rollback.actions_created, undoable_successes, rollback.rolled_back);
        r["rolled_back"] = godot_autopilot::util::JsonValue(rollback.rolled_back);
        r["rollback_partial"] = godot_autopilot::util::JsonValue(report.partial);
        rollback_done = true;
      } else {
        rollback_skipped_reason = "undo rollback did not complete";
      }
    } else if (rollback_skipped_reason.empty()) {
      rollback_skipped_reason = "undo history is unavailable";
    }
    if (!rollback_done) {
      batch_detail::stamp_rollback_skipped(r, rollback_skipped_reason);
    }
  }
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "batch_execute completed");
  return r;
}

godot_autopilot::util::JsonValue handle_code_execute(const godot_autopilot::util::JsonValue &args) {
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "code_execute called");

  ExecContext ctx;
  auto *src = args.Find("source_code");
  if (!src || !src->IsString()) {
    godot_autopilot::util::JsonValue e(godot_autopilot::util::JsonValue::object_tag);
    e["error"] = godot_autopilot::util::JsonValue("missing required parameter: source_code");
    return e;
  }
  if (src->GetString().empty())
    return util::error_json("source_code must not be empty");
  static constexpr const char *allowed[] = {
      "source_code", "function_name", "timeout_ms", "auto_owner"};
  if (args.IsObject()) {
    for (const auto &entry : args.GetObject()) {
      bool known = false;
      for (const char *key : allowed)
        if (entry.first == key) {
          known = true;
          break;
        }
      if (!known)
        return util::error_json("unknown parameter for code_execute: " +
                                entry.first);
    }
  }

  ctx.source_code = src->GetString();
  ctx.func_name = "_run";
  if (auto *fn = args.Find("function_name")) {
    if (!fn->IsString() || fn->GetString().empty())
      return util::error_json("function_name must be a non-empty string");
    ctx.func_name = fn->GetString();
  }

  const int max_timeout = max_timeout_ms();
  ctx.timeout_ms = CODE_EXEC_DEFAULT_TIMEOUT_MS;
  if (auto *tm = args.Find("timeout_ms")) {
    if (!tm->IsInt() || tm->GetInt() <= 0 || tm->GetInt() > max_timeout)
      return util::error_json("timeout_ms must be an integer between 1 and " +
                               std::to_string(max_timeout));
    ctx.timeout_ms = static_cast<int>(tm->GetInt());
  }
  if (ctx.timeout_ms <= 0)
    ctx.timeout_ms = CODE_EXEC_DEFAULT_TIMEOUT_MS;
  ctx.timeout_ms = std::min(ctx.timeout_ms, max_timeout);

  ctx.auto_owner = true;
  if (auto *ao = args.Find("auto_owner")) {
    if (!ao->IsBool())
      return util::error_json("auto_owner must be a boolean");
    ctx.auto_owner = ao->GetBool();
  }

  ctx.start_time = std::chrono::steady_clock::now();

  std::string error_out;
  if (!check_source_safety(ctx, error_out))
    return util::error_json(error_out);
  if (!build_wrapped_source(ctx, error_out))
    return util::error_json(error_out);
  if (!compile_and_map_errors(ctx, error_out))
    return util::error_json(error_out);
  if (!run_with_timeout(ctx, error_out)) {
    if (ctx.timed_out) {
      reconcile_leaked_children(ctx);
      return dispatch::exec_timeout_result(ctx.timeout_ms,
                                           ctx.execution_time_ms);
    }
    return util::error_json(error_out);
  }
  reconcile_leaked_children(ctx);

  godot_autopilot::util::JsonValue r = build_exec_result(ctx);
  LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                            "code_execute completed");
  return r;
}

} // namespace code_exec_ops
} // namespace godot_autopilot
