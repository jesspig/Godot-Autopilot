#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "core/control/catalog_service.hpp"
#include "core/control/control_service.hpp"
#include "core/control/gcp_dispatcher.hpp"
#include "core/control/job_service.hpp"
#include "core/protocol/gcp_envelope.hpp"
#include "core/transport/ipc_transport.hpp"
#include "util/json_value.hpp"

namespace {

using namespace gda;
using godot_autopilot::util::JsonValue;
namespace ipc_transport = godot_autopilot::ipc_transport;

JsonValue load_json(const std::filesystem::path &path) {
  std::ifstream input(path, std::ios::binary);
  if (!input.good()) {
    throw std::runtime_error("contract fixture not found: " + path.generic_string());
  }
  const std::string text((std::istreambuf_iterator<char>(input)),
                         std::istreambuf_iterator<char>());
  return JsonValue::Parse(text);
}

std::string string_field(const JsonValue &doc, const std::string &key,
                         const std::string &fallback) {
  const JsonValue *value = doc.Find(key);
  return value != nullptr && value->IsString() ? value->GetString() : fallback;
}

std::int64_t int_field(const JsonValue &doc, const std::string &key,
                       std::int64_t fallback) {
  const JsonValue *value = doc.Find(key);
  return value != nullptr && value->IsInt() ? value->GetInt() : fallback;
}

struct FixtureSet {
  JsonValue auth_request;
  JsonValue auth_response;
  JsonValue call_start;
  JsonValue result_ok;
  JsonValue result_error;
  JsonValue catalog_entry;
  JsonValue error_codes;
  JsonValue protocol;

  explicit FixtureSet(const std::filesystem::path &dir)
      : auth_request(load_json(dir / "auth_request.json")),
        auth_response(load_json(dir / "auth_response.json")),
        call_start(load_json(dir / "call_start.json")),
        result_ok(load_json(dir / "result_ok.json")),
        result_error(load_json(dir / "result_error.json")),
        catalog_entry(load_json(dir / "catalog_entry.json")),
        error_codes(load_json(dir / "error_codes.json")),
        protocol(load_json(dir / "protocol.json")) {}
};

std::string result_json(const gcp::GcpEnvelope &request,
                        const JsonValue &fixture) {
  const JsonValue *params = fixture.Find("params");
  if (params == nullptr || !params->IsArray() || params->Size() == 0) {
    return std::string();
  }
  const JsonValue &entry = (*params)[0];
  JsonValue out = JsonValue::Parse(string_field(entry, "value", "{}"));
  if (out.IsObject()) {
    out["request_id"] = JsonValue(request.id);
  }
  return out.Dump();
}

std::string response_frame(const gcp::GcpEnvelope &request,
                           const JsonValue &fixture, gcp::Status status,
                           gcp::ErrorCode error, const std::string &message,
                           const std::string &payload,
                           const std::string &task_id) {
  gcp::GcpEnvelope out;
  out.v = static_cast<int>(int_field(fixture, "v", gcp::kEnvelopeVersion));
  out.kind = gcp::Kind::response;
  out.id = "r-" + request.id;
  if (out.id.size() > gcp::kMaxIdLength) {
    out.id.resize(gcp::kMaxIdLength);
  }
  out.instance_id = request.instance_id.empty()
                        ? string_field(fixture, "instance_id", std::string())
                        : request.instance_id;
  out.method = request.method;
  out.trace = request.trace;
  out.deadline_ms = request.deadline_ms > 0
                        ? request.deadline_ms
                        : int_field(fixture, "deadline_ms",
                                    gcp::kDefaultDeadlineMs);
  out.request_id = request.id.empty() ? std::string("unknown") : request.id;
  out.status = status;
  out.error = error;
  out.error_message = message;
  if (!payload.empty()) {
    out.params.push_back(gcp::Param{"result", payload});
  }
  if (!task_id.empty()) {
    out.task_id = task_id;
  }
  std::string text;
  return control::GcpDispatcher::encode(out, text) ? text : std::string();
}

control::CatalogEntry catalog_from_fixture(const JsonValue &entry) {
  control::CatalogEntry out;
  out.name = string_field(entry, "name", "mock_tool");
  out.description = string_field(entry, "description", "mock tool");
  out.category = string_field(entry, "category", "mock-cat");
  const JsonValue *tags = entry.Find("tags");
  if (tags != nullptr && tags->IsArray()) {
    for (const JsonValue &tag : tags->GetArray()) {
      if (tag.IsString()) {
        out.tags.push_back(tag.GetString());
      }
    }
  }
  const JsonValue *aliases = entry.Find("aliases");
  if (aliases != nullptr && aliases->IsArray()) {
    for (const JsonValue &alias : aliases->GetArray()) {
      if (alias.IsString()) {
        out.aliases.push_back(alias.GetString());
      }
    }
  }
  const JsonValue *mutating = entry.Find("mutating");
  out.mutating = mutating != nullptr && mutating->IsBool() && mutating->GetBool();
  const JsonValue *high_risk = entry.Find("high_risk");
  out.high_risk =
      high_risk != nullptr && high_risk->IsBool() && high_risk->GetBool();
  return out;
}

} // namespace

int main(int argc, char **argv) {
  try {
    const std::filesystem::path fixture_dir =
        argc > 1 ? std::filesystem::path(argv[1])
                 : std::filesystem::path("tests/contract/fixtures");
    const FixtureSet fixtures(fixture_dir);
    const std::string token = string_field(*fixtures.auth_request.Find("params"),
                                           "gda_token", std::string());
    const std::string instance_id =
        string_field(fixtures.call_start, "instance_id", std::string());
    if (token.empty() || instance_id.empty()) {
      std::cerr << "contract fixtures lack a token or instance_id" << std::endl;
      return 1;
    }

    ipc_transport::IpcTransport transport;
    std::string error;
    if (!transport.listen_tcp("127.0.0.1", 0, token, error)) {
      std::cerr << "listen failed: " << error << std::endl;
      return 1;
    }

    control::ControlService service;
    service.catalog().add(catalog_from_fixture(fixtures.catalog_entry));
    control::GcpDispatcher dispatcher(service, instance_id);

    transport.set_line_handler(
        [&](std::uint64_t connection_id, const std::string &text) {
          gcp::GcpEnvelope request;
          std::string decode_error;
          if (!control::GcpDispatcher::decode(text, request, decode_error)) {
            const control::DispatchResult failure =
                dispatcher.handle_frame(connection_id, text);
            if (!failure.response_text.empty()) {
              transport.queue_line(connection_id, failure.response_text);
            }
            return;
          }

          if (request.method == "call.start") {
            const std::string *tool = gcp::find_param(request.params, "tool");
            const std::string tool_name = tool == nullptr ? std::string() : *tool;
            const std::string payload = result_json(request, fixtures.result_ok);
            std::string frame;
            std::string task_id;
            if (tool_name == "mock_denied") {
              frame = response_frame(
                  request, fixtures.result_error, gcp::Status::error,
                  gcp::error_from_numeric(
                      static_cast<int>(int_field(fixtures.result_error, "error", 0))),
                  string_field(fixtures.result_error, "error_message", std::string()),
                  std::string(), std::string());
            } else if (tool_name == "task_echo") {
              task_id = "task-" + request.id;
              JsonValue pending(JsonValue::object_tag);
              pending["task_id"] = JsonValue(task_id);
              pending["state"] = JsonValue("running");
              frame = response_frame(request, fixtures.result_ok,
                                     gcp::Status::pending, gcp::ErrorCode::none,
                                     std::string(), pending.Dump(), task_id);
              const std::int64_t now =
                  std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::system_clock::now().time_since_epoch())
                      .count();
              const control::TaskKey key{request.instance_id, 0, task_id};
              service.jobs().create(request.instance_id, 0, task_id, 0, now);
              service.jobs().advance(key, gcp::TaskState::running, now);
              service.jobs().set_result(key, payload, now);
              service.jobs().advance(key, gcp::TaskState::succeeded, now);
            } else {
              frame = response_frame(request, fixtures.result_ok,
                                     gcp::Status::ok, gcp::ErrorCode::none,
                                     std::string(), payload, std::string());
            }
            if (!frame.empty()) {
              transport.queue_line(connection_id, frame);
            }
            dispatcher.publish_event("task.updated", payload, connection_id,
                                    request.trace.traceparent, task_id,
                                    request.id);
          } else if (request.method == "call.get") {
            const std::string *task_id = gcp::find_param(request.params, "task_id");
            const control::TaskKey key{request.instance_id, 0,
                                       task_id == nullptr ? std::string() : *task_id};
            const std::optional<control::TaskRecord> record = service.jobs().get(key);
            if (record.has_value() &&
                record->state == gcp::TaskState::succeeded) {
              JsonValue task(JsonValue::object_tag);
              task["task_id"] = JsonValue(record->key.task_id);
              task["state"] = JsonValue(gcp::to_string(record->state));
              task["progress"] = JsonValue(std::int64_t(100));
              task["error"] = JsonValue(std::int64_t(0));
              task["error_message"] = JsonValue(std::string());
              const JsonValue parsed = JsonValue::Parse(result_json(request, fixtures.result_ok));
              task["result"] = parsed.Find("payload") == nullptr
                                   ? JsonValue(record->result)
                                   : *parsed.Find("payload");
              transport.queue_line(connection_id,
                                   response_frame(request, fixtures.result_ok,
                                                  gcp::Status::ok, gcp::ErrorCode::none,
                                                  std::string(), task.Dump(),
                                                  record->key.task_id));
            } else {
              const control::DispatchResult result =
                  dispatcher.handle_frame(connection_id, text);
              if (!result.response_text.empty()) {
                transport.queue_line(connection_id, result.response_text);
              }
            }
          } else {
            if (request.method == "events.subscribe") {
              for (gcp::Param &param : request.params) {
                if (param.key == "event_type" && param.value == "all") {
                  param.value.clear();
                }
              }
              std::string adjusted;
              if (!control::GcpDispatcher::encode(request, adjusted)) {
                return;
              }
              const control::DispatchResult adjusted_result =
                  dispatcher.handle_frame(connection_id, adjusted);
              if (!adjusted_result.response_text.empty()) {
                transport.queue_line(connection_id, adjusted_result.response_text);
              }
              for (const control::OutboxEntry &event : dispatcher.drain_events()) {
                transport.queue_line(event.connection_id, event.frame);
              }
              return;
            }
            const control::DispatchResult result =
                dispatcher.handle_frame(connection_id, text);
            if (!result.response_text.empty()) {
              transport.queue_line(connection_id, result.response_text);
            }
          }
          for (const control::OutboxEntry &event : dispatcher.drain_events()) {
            transport.queue_line(event.connection_id, event.frame);
          }
        });

    std::cout << "gda_contract_server port=" << transport.port() << std::endl;
    while (transport.is_listening()) {
      transport.pump();
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    transport.stop();
    return 0;
  } catch (const std::exception &failure) {
    std::cerr << "gda_contract_server: " << failure.what() << std::endl;
    return 1;
  }
}
