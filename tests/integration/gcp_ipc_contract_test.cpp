#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "core/control/control_service.hpp"
#include "core/control/gcp_dispatcher.hpp"
#include "core/control/gcp_tool_arguments.hpp"
#include "core/protocol/gcp_envelope.hpp"
#include "core/transport/ipc_framing.hpp"
#include "core/transport/ipc_transport.hpp"
#include "tools/base/job_wait.hpp"
#include "support/gcp_dispatcher_fixture.hpp"
#include "util/json_value.hpp"

namespace {

using namespace gda;
using namespace gda::control::fixture;
namespace ipc_framing = godot_autopilot::ipc_framing;
namespace ipc_transport = godot_autopilot::ipc_transport;

std::string read_contract_fixture(const std::string &name) {
  const std::vector<std::string> roots = {
      "tests/contract/fixtures/",
      "../tests/contract/fixtures/",
      "../../tests/contract/fixtures/",
      "../../../tests/contract/fixtures/"};
  for (const std::string &root : roots) {
    std::ifstream stream(root + name);
    if (!stream.good()) {
      continue;
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    return buffer.str();
  }
  return std::string();
}

} // namespace

TEST(GcpIpcContractTest, LengthPrefixCarriesGcpEnvelopeRoundTrip) {
  const std::string request_text =
      control::fixture::make_request_json("hello", "ipc-1", "inst-1");
  const std::string wire = ipc_framing::encode_length_prefixed(request_text);
  const ipc_framing::ExtractedFrames extracted =
      ipc_framing::extract_length_prefixed(wire, ipc_framing::kMaxFrameBytes);
  ASSERT_EQ(extracted.frames.size(), 1u);
  EXPECT_FALSE(extracted.overflow);
  EXPECT_TRUE(extracted.remainder.empty());

  control::ControlService service;
  control::GcpDispatcher dispatcher(service, "inst-1");
  const control::DispatchResult result =
      dispatcher.handle_frame(1, extracted.frames.front());
  ASSERT_FALSE(result.response_text.empty());

  const std::string response_wire =
      ipc_framing::encode_length_prefixed(result.response_text);
  const ipc_framing::ExtractedFrames response_frames =
      ipc_framing::extract_length_prefixed(response_wire,
                                           ipc_framing::kMaxFrameBytes);
  ASSERT_EQ(response_frames.frames.size(), 1u);
  bool ok = false;
  const gcp::GcpEnvelope response =
      control::fixture::parse_response(response_frames.frames.front(), ok);
  ASSERT_TRUE(ok);
  EXPECT_EQ(response.kind, gcp::Kind::response);
  ASSERT_TRUE(response.request_id.has_value());
  EXPECT_EQ(*response.request_id, "ipc-1");
  EXPECT_EQ(response.status, gcp::Status::ok);
  EXPECT_TRUE(gcp::validate_envelope(response).empty());
}

TEST(GcpIpcContractTest, SharedFixturesCoverBothSidesOfTheContract) {
  const std::string call_text = read_contract_fixture("call_start.json");
  const std::string ok_text = read_contract_fixture("result_ok.json");
  const std::string error_text = read_contract_fixture("result_error.json");
  const std::string catalog_text = read_contract_fixture("catalog_entry.json");
  const std::string codes_text = read_contract_fixture("error_codes.json");
  const std::string protocol_text = read_contract_fixture("protocol.json");
  const std::string auth_text = read_contract_fixture("auth_request.json");
  const std::string auth_ok_text = read_contract_fixture("auth_response.json");
  const std::string auth_reject_text = read_contract_fixture("auth_reject.json");
  ASSERT_FALSE(call_text.empty());
  ASSERT_FALSE(ok_text.empty());
  ASSERT_FALSE(error_text.empty());
  ASSERT_FALSE(catalog_text.empty());
  ASSERT_FALSE(codes_text.empty());
  ASSERT_FALSE(protocol_text.empty());
  ASSERT_FALSE(auth_text.empty());
  ASSERT_FALSE(auth_ok_text.empty());
  ASSERT_FALSE(auth_reject_text.empty());

  const godot_autopilot::util::JsonValue call = godot_autopilot::util::JsonValue::Parse(call_text);
  const godot_autopilot::util::JsonValue ok = godot_autopilot::util::JsonValue::Parse(ok_text);
  const godot_autopilot::util::JsonValue failed = godot_autopilot::util::JsonValue::Parse(error_text);
  const godot_autopilot::util::JsonValue catalog = godot_autopilot::util::JsonValue::Parse(catalog_text);
  const godot_autopilot::util::JsonValue codes = godot_autopilot::util::JsonValue::Parse(codes_text);
  const godot_autopilot::util::JsonValue protocol = godot_autopilot::util::JsonValue::Parse(protocol_text);
  const godot_autopilot::util::JsonValue auth = godot_autopilot::util::JsonValue::Parse(auth_text);
  const godot_autopilot::util::JsonValue auth_ok = godot_autopilot::util::JsonValue::Parse(auth_ok_text);
  const godot_autopilot::util::JsonValue auth_reject = godot_autopilot::util::JsonValue::Parse(auth_reject_text);

  ASSERT_TRUE(call.IsObject());
  ASSERT_TRUE(ok.IsObject());
  ASSERT_TRUE(failed.IsObject());
  ASSERT_TRUE(catalog.IsObject());
  ASSERT_TRUE(codes.IsObject());
  ASSERT_TRUE(protocol.IsObject());
  ASSERT_TRUE(auth.IsObject());
  ASSERT_TRUE(auth_ok.IsObject());
  ASSERT_TRUE(auth_reject.IsObject());

  const godot_autopilot::util::JsonValue *call_id = call.Find("id");
  const godot_autopilot::util::JsonValue *instance = call.Find("instance_id");
  const godot_autopilot::util::JsonValue *ok_request = ok.Find("request_id");
  const godot_autopilot::util::JsonValue *ok_instance = ok.Find("instance_id");
  ASSERT_NE(call_id, nullptr);
  ASSERT_NE(instance, nullptr);
  ASSERT_NE(ok_request, nullptr);
  ASSERT_NE(ok_instance, nullptr);
  ASSERT_TRUE(call_id->IsString());
  ASSERT_TRUE(instance->IsString());
  ASSERT_TRUE(ok_request->IsString());
  ASSERT_TRUE(ok_instance->IsString());
  EXPECT_EQ(ok_request->GetString(), call_id->GetString());
  EXPECT_EQ(ok_instance->GetString(), instance->GetString());
  const godot_autopilot::util::JsonValue *call_version = call.Find("v");
  const godot_autopilot::util::JsonValue *ok_version = ok.Find("v");
  ASSERT_NE(call_version, nullptr);
  ASSERT_NE(ok_version, nullptr);
  EXPECT_EQ(call_version->GetInt(), ok_version->GetInt());

  const godot_autopilot::util::JsonValue *error_code = failed.Find("error");
  ASSERT_NE(error_code, nullptr);
  ASSERT_TRUE(error_code->IsInt());
  const std::string code_key = std::to_string(error_code->GetInt());
  const godot_autopilot::util::JsonValue *exit_code = codes.Find(code_key);
  ASSERT_NE(exit_code, nullptr);
  EXPECT_TRUE(exit_code->IsInt());
  const godot_autopilot::util::JsonValue *protocol_errors = protocol.Find("error_codes");
  ASSERT_NE(protocol_errors, nullptr);
  const godot_autopilot::util::JsonValue *confirmation = protocol_errors->Find("confirmation_required");
  ASSERT_NE(confirmation, nullptr);
  EXPECT_EQ(confirmation->GetInt(), error_code->GetInt());

  const godot_autopilot::util::JsonValue *catalog_name = catalog.Find("name");
  ASSERT_NE(catalog_name, nullptr);
  EXPECT_TRUE(catalog_name->IsString());
  EXPECT_FALSE(catalog_name->GetString().empty());
  const godot_autopilot::util::JsonValue *auth_params = auth.Find("params");
  ASSERT_NE(auth_params, nullptr);
  EXPECT_TRUE(auth_params->IsObject());
  EXPECT_NE(auth_params->Find("gda_token"), nullptr);
  const godot_autopilot::util::JsonValue *auth_ok_status = auth_ok.Find("status");
  const godot_autopilot::util::JsonValue *auth_reject_status = auth_reject.Find("status");
  ASSERT_NE(auth_ok_status, nullptr);
  ASSERT_NE(auth_reject_status, nullptr);
  EXPECT_EQ(auth_ok_status->GetString(), "ok");
  EXPECT_EQ(auth_reject_status->GetString(), "error");

  gcp::GcpEnvelope request;
  std::string decode_error;
  ASSERT_TRUE(control::GcpDispatcher::decode(call_text, request, decode_error)) << decode_error;
  EXPECT_EQ(request.method, "call.start");
  EXPECT_EQ(request.id, call_id->GetString());
  control::ControlService service;
  control::fixture::RecordingSink sink;
  control::GcpDispatcher dispatcher(service, instance->GetString(), &sink);
  const control::DispatchResult result = dispatcher.handle_frame(1, call_text);
  EXPECT_EQ(result.status, gcp::Status::ok);
  EXPECT_EQ(result.request_id, call_id->GetString());
  EXPECT_EQ(sink.call_count(), 1u);
}

TEST(GcpIpcContractTest, IpcBudgetsAndFrameLimitsArePreserved) {
  EXPECT_EQ(ipc_framing::kLengthPrefixBytes, 4u);
  EXPECT_EQ(ipc_framing::kMaxFrameBytes, 4u * 1024u * 1024u);
  EXPECT_EQ(ipc_framing::max_wire_buffer_bytes(),
            ipc_framing::kMaxFrameBytes + ipc_framing::kLengthPrefixBytes);
  EXPECT_EQ(ipc_transport::kMaxIpcConnections, 8u);
  EXPECT_EQ(ipc_transport::kMaxIpcInFlight, 16u);
  EXPECT_EQ(
      std::chrono::duration_cast<std::chrono::minutes>(
          ipc_transport::kIpcIdleTimeout)
          .count(),
      10);
}

TEST(GcpIpcContractTest, AuthFrameIsSeparatedFromGcpEnvelope) {
  const std::string auth_frame = read_contract_fixture("auth_request.json");
  ASSERT_FALSE(auth_frame.empty());
  const std::string wire = ipc_framing::encode_length_prefixed(auth_frame);
  const ipc_framing::ExtractedFrames extracted =
      ipc_framing::extract_length_prefixed(wire, ipc_framing::kMaxFrameBytes);
  ASSERT_EQ(extracted.frames.size(), 1u);

  control::ControlService service;
  control::fixture::RecordingSink sink;
  control::GcpDispatcher dispatcher(service, "inst-1", &sink);
  const control::DispatchResult result =
      dispatcher.handle_frame(2, extracted.frames.front());
  EXPECT_EQ(result.state, control::DispatchState::auth_ignored);
  EXPECT_TRUE(result.response_text.empty());
  EXPECT_EQ(result.response_text.find("test-token"), std::string::npos);
  const std::string auth_response = read_contract_fixture("auth_response.json");
  ASSERT_FALSE(auth_response.empty());
  EXPECT_NE(auth_response.find("\"kind\":\"auth_response\""), std::string::npos);
}

TEST(GcpIpcContractTest, UnsubscribeTokenIsIntegerOnGcpPath) {
  const std::string request_text = control::fixture::make_request_json(
      "call.start", "9", "inst-1",
      {{"tool", "csharp_unsubscribe_event"},
       {"action", "unsubscribe"},
       {"token", "7"}});
  const std::string wire = ipc_framing::encode_length_prefixed(request_text);
  const ipc_framing::ExtractedFrames extracted =
      ipc_framing::extract_length_prefixed(wire, ipc_framing::kMaxFrameBytes);
  ASSERT_EQ(extracted.frames.size(), 1u);
  gcp::GcpEnvelope request;
  std::string decode_error;
  ASSERT_TRUE(control::GcpDispatcher::decode(extracted.frames.front(), request,
                                         decode_error));
  const std::string *gcp_token = gcp::find_param(request.params, "token");
  ASSERT_NE(gcp_token, nullptr);
  EXPECT_EQ(*gcp_token, "7");

  const godot_autopilot::control::GcpArgumentBuildResult built =
      godot_autopilot::control::build_gcp_tool_arguments(
          request.params, {{"token", "integer"}});
  ASSERT_TRUE(built.ok) << built.error;
  const godot_autopilot::util::JsonValue *built_token =
      built.arguments.Find("token");
  ASSERT_NE(built_token, nullptr);
  ASSERT_TRUE(built_token->IsInt());
  EXPECT_EQ(built_token->GetInt(), 7);
}

TEST(GcpIpcContractTest, LegacyToolsCallFrameNeverExecutesATool) {
  const std::string legacy =
      R"({"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"csharp_unsubscribe_event","arguments":{"action":"unsubscribe","token":7}}})";
  const godot_autopilot::util::JsonValue doc =
      godot_autopilot::util::JsonValue::Parse(legacy);
  EXPECT_FALSE(control::GcpDispatcher::looks_like_gcp(doc));

  control::ControlService service;
  control::fixture::RecordingSink sink;
  control::GcpDispatcher dispatcher(service, "inst-1", &sink);
  const control::DispatchResult result = dispatcher.handle_frame(9, legacy);
  EXPECT_EQ(result.state, control::DispatchState::decode_failed);
  bool parsed = false;
  const gcp::GcpEnvelope response =
      control::fixture::parse_response(result.response_text, parsed);
  ASSERT_TRUE(parsed);
  EXPECT_EQ(response.status, gcp::Status::error);
  EXPECT_EQ(response.error, gcp::ErrorCode::result_unknown);
  EXPECT_EQ(sink.call_count(), 0u);
}

TEST(GcpIpcContractTest, WrittenRequestIsNotRetriedAndMarksResultUnknown) {
  control::ControlService service;
  control::fixture::RecordingSink sink;
  control::GcpDispatcher dispatcher(service, "inst-1", &sink);
  const std::string request_text = control::fixture::make_request_json(
      "call.start", "ipc-call-1", "inst-1", {{"tool", "scene"}});
  const std::string wire = ipc_framing::encode_length_prefixed(request_text);
  const ipc_framing::ExtractedFrames first_extracted =
      ipc_framing::extract_length_prefixed(wire, ipc_framing::kMaxFrameBytes);
  ASSERT_EQ(first_extracted.frames.size(), 1u);

  const control::DispatchResult first =
      dispatcher.handle_frame(3, first_extracted.frames.front());
  bool ok = false;
  const gcp::GcpEnvelope first_response =
      control::fixture::parse_response(first.response_text, ok);
  ASSERT_TRUE(ok);
  EXPECT_EQ(first_response.status, gcp::Status::ok);
  dispatcher.mark_written("ipc-call-1");

  const ipc_framing::ExtractedFrames retry_extracted =
      ipc_framing::extract_length_prefixed(wire, ipc_framing::kMaxFrameBytes);
  ASSERT_EQ(retry_extracted.frames.size(), 1u);
  const control::DispatchResult retry =
      dispatcher.handle_frame(3, retry_extracted.frames.front());
  const gcp::GcpEnvelope retry_response =
      control::fixture::parse_response(retry.response_text, ok);
  ASSERT_TRUE(ok);
  EXPECT_EQ(retry.state, control::DispatchState::duplicate_rejected);
  EXPECT_EQ(retry_response.error, gcp::ErrorCode::result_unknown);
  EXPECT_EQ(sink.call_count(), 1u);
}

TEST(GcpIpcContractTest, TaskCancelCancelsToolSideDeferredInSharedJobService) {
  control::ControlService service;
  control::GcpDispatcher dispatcher(service, "inst-1");
  EXPECT_EQ(&service.jobs(), &godot_autopilot::job_wait::service());

  const std::string task_id =
      godot_autopilot::job_wait::start("game", 77, 1000, "eval");
  ASSERT_FALSE(task_id.empty());
  ASSERT_TRUE(godot_autopilot::job_wait::get(task_id).has_value());

  const std::string cancel_text = control::fixture::make_request_json(
      "task.cancel", "cancel-deferred", "inst-1",
      {{"generation", "0"}, {"task_id", task_id}});
  const control::DispatchResult result = dispatcher.handle_frame(11, cancel_text);
  bool parsed = false;
  const gcp::GcpEnvelope response =
      control::fixture::parse_response(result.response_text, parsed);
  ASSERT_TRUE(parsed);
  EXPECT_EQ(response.status, gcp::Status::ok);

  const std::optional<control::TaskRecord> record =
      godot_autopilot::job_wait::get(task_id);
  ASSERT_TRUE(record.has_value());
  EXPECT_EQ(record->state, gcp::TaskState::cancelling);
  EXPECT_TRUE(godot_autopilot::job_wait::release(task_id));
}

TEST(GcpIpcContractTest, EventOutboxFramesAreLengthPrefixedGcpEvents) {
  control::ControlService service;
  control::GcpDispatcher dispatcher(service, "inst-1");
  ASSERT_TRUE(dispatcher.publish_event("task.updated", "one", 4,
                                       control::fixture::make_traceparent(1)));
  ASSERT_TRUE(dispatcher.publish_event("task.updated", "two", 4,
                                       control::fixture::make_traceparent(2)));

  std::string wire;
  const std::vector<control::OutboxEntry> events = dispatcher.drain_events();
  ASSERT_EQ(events.size(), 2u);
  for (const control::OutboxEntry &event : events) {
    EXPECT_EQ(event.connection_id, 4u);
    wire += ipc_framing::encode_length_prefixed(event.frame);
  }
  const ipc_framing::ExtractedFrames extracted =
      ipc_framing::extract_length_prefixed(wire, ipc_framing::kMaxFrameBytes);
  ASSERT_EQ(extracted.frames.size(), 2u);
  bool ok = false;
  const gcp::GcpEnvelope first =
      control::fixture::parse_response(extracted.frames[0], ok);
  ASSERT_TRUE(ok);
  const gcp::GcpEnvelope second =
      control::fixture::parse_response(extracted.frames[1], ok);
  ASSERT_TRUE(ok);
  EXPECT_EQ(first.kind, gcp::Kind::event);
  EXPECT_EQ(second.kind, gcp::Kind::event);
  EXPECT_EQ(first.seq, 1u);
  EXPECT_EQ(second.seq, 2u);
  EXPECT_TRUE(gcp::validate_envelope(first).empty());
  EXPECT_TRUE(gcp::validate_envelope(second).empty());
}

