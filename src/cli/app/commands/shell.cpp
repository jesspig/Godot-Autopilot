#include "app/commands/shell.hpp"

#include <cstdio>
#include <string>
#include <vector>

#include "app/commands/helpers.hpp"
#include "app/native.hpp"
#include "app/output.hpp"
#include "model/json_parse.hpp"
#include "model/json_text.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "services/gcp/request.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

constexpr std::size_t kShellRequestMaxBytes = 4u * 1024u * 1024u;
constexpr std::size_t kShellArgvMaxBytes = 64u * 1024u;

void emit_frame(const JsonValue& frame) {
  std::string text = frame.dump_compact();
  text.push_back('\n');
  gda::cli::platform::write_stdout(text);
}

JsonValue error_frame(const std::string& id, const std::string& message) {
  JsonValue frame = JsonValue::object();
  frame.set("type", JsonValue::string("error"));
  frame.set("id", JsonValue::string(id));
  frame.set("error", JsonValue::string(message));
  return frame;
}

std::string read_stdin_all() {
  std::string text;
  char buffer[4096];
  std::size_t count = 0;
  while ((count = std::fread(buffer, 1, sizeof(buffer), stdin)) > 0) {
    text.append(buffer, count);
  }
  return text;
}

}  // namespace

int shell_run(const CommandContext& context, const std::string& stdin_text, const ChannelFactory& factory) {
  std::string protocol;
  if (!context.options->text("--protocol", protocol)) protocol = "text";
  if (protocol != "ndjson") {
    return report_failure(context, "shell.run", "gda shell only supports --protocol ndjson in this stage.",
                          std::string(), 3, false, true);
  }
  const std::string input = stdin_text.empty() ? read_stdin_all() : stdin_text;
  std::size_t start = 0;
  while (start <= input.size()) {
    const std::size_t end = input.find('\n', start);
    std::string line = end == std::string::npos ? input.substr(start) : input.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty()) {
      if (line.size() > kShellRequestMaxBytes) {
        emit_frame(error_frame("usage", "shell ndjson request exceeds " +
                                             std::to_string(kShellRequestMaxBytes) + " bytes."));
      } else {
        JsonValue request;
        std::string parse_error;
        if (!gda::cli::model::parse_json(line, request, parse_error) || !request.is_object()) {
          emit_frame(error_frame("usage", "shell ndjson line is not valid JSON."));
        } else {
          const JsonValue* id_value = request.find("id");
          if (id_value == nullptr || !id_value->is_string() || id_value->as_string().empty()) {
            emit_frame(error_frame("usage", "shell ndjson request requires a string id."));
          } else {
            const std::string id = id_value->as_string();
            const JsonValue* argv = request.find("argv");
            if (argv == nullptr || !argv->is_array()) {
              emit_frame(error_frame(id, "shell ndjson run requires argv: string[]."));
            } else {
              std::size_t bytes = 0;
              bool rejected = false;
              for (const JsonValue& item : argv->items()) {
                if (!item.is_string()) {
                  rejected = true;
                  break;
                }
                const std::string text = item.as_string();
                if (text == ";" || text == "|" || text == "&" || text == "`" || text == "$(" ||
                    text == "${") {
                  emit_frame(error_frame(id, "shell ndjson run rejects shell operator argv elements."));
                  rejected = true;
                  break;
                }
                bytes += text.size();
              }
              if (!rejected && bytes > kShellArgvMaxBytes) {
                emit_frame(error_frame(id, "shell ndjson run argv exceeds " + std::to_string(kShellArgvMaxBytes) +
                                                " bytes."));
                rejected = true;
              }
              if (!rejected) {
                const target::TargetResult resolution = target::resolve_native_target(
                    selector_from(*context.options), context.targets, context.cwd, context.plugin_root);
                if (!resolution.ok) {
                  emit_frame(error_frame(id, resolution.failure.message));
                } else if (!resolution.target.has_endpoint) {
                  emit_frame(error_frame(id, "no native IPC endpoint is available; pass --socket or --id."));
                } else {
                  std::vector<services::gcp::RequestParam> params;
                  params.push_back({"argv", argv->dump_compact(), ""});
                  const NativeCall call = native_tool_call(resolution.target.endpoint, "shell_run", params,
                                                      native_identity(resolution.target),
                                                      request_timeout_millis(*context.options), factory);
                  if (!call.ok) {
                    emit_frame(error_frame(id, call.message));
                  } else {
                    JsonValue frame = JsonValue::object();
                    frame.set("type", JsonValue::string("result"));
                    frame.set("id", JsonValue::string(id));
                    frame.set("ok", JsonValue::boolean(true));
                    frame.set("result", call.result);
                    emit_frame(frame);
                  }
                }
              }
            }
          }
        }
      }
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
  JsonValue shutdown = JsonValue::object();
  shutdown.set("type", JsonValue::string("shutdown"));
  shutdown.set("id", JsonValue::string("eof"));
  shutdown.set("ok", JsonValue::boolean(true));
  emit_frame(shutdown);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
