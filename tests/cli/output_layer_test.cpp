#include <gtest/gtest.h>

#include <string>

#include "model/envelope.hpp"
#include "model/exit_codes.hpp"
#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "model/payload.hpp"
#include "spec/command_spec.hpp"
#include "spec/command_tables.hpp"

using gda::cli::model::EnvelopeMeta;
using gda::cli::model::ExitCode;
using gda::cli::model::ExtractOptions;
using gda::cli::model::ExtractResult;
using gda::cli::model::ExtractStatus;
using gda::cli::model::JsonValue;

TEST(ExitCodes, SixStatesMatchManifestTable) {
  for (std::size_t index = 0; index < gda::cli::spec::kExitCodeCount; ++index) {
    const gda::cli::spec::ExitCodeSpec& spec = gda::cli::spec::kExitCodes[index];
    const ExitCode code = gda::cli::model::exit_code_from_value(spec.code);
    EXPECT_EQ(gda::cli::model::exit_value(code), spec.code);
    EXPECT_EQ(gda::cli::model::exit_code_meaning(code), spec.meaning);
  }
}

TEST(ExitCodes, GcpMappingMatchesTable) {
  EXPECT_EQ(gda::cli::model::exit_code_for_gcp_error(0), ExitCode::kSuccess);
  EXPECT_EQ(gda::cli::model::exit_code_for_gcp_error(1), ExitCode::kToolFailure);
  EXPECT_EQ(gda::cli::model::exit_code_for_gcp_error(6), ExitCode::kTransport);
  EXPECT_EQ(gda::cli::model::exit_code_for_gcp_error(13), ExitCode::kConfirmationRequired);
  EXPECT_EQ(gda::cli::model::exit_code_for_gcp_error(-32601), ExitCode::kToolFailure);
  EXPECT_EQ(gda::cli::model::exit_code_for_gcp_error(999), ExitCode::kToolFailure);
}

TEST(Envelope, SuccessShapeAndOrder) {
  EnvelopeMeta meta;
  meta.instance_id = "inst-1";
  JsonValue data = JsonValue::object();
  data.set("version", JsonValue::string("0.3.8-dev"));
  const JsonValue envelope = gda::cli::model::success_envelope("--version", std::move(data), meta, JsonValue::array());
  EXPECT_EQ(envelope.dump_compact(),
            "{\"schema_version\":1,\"ok\":true,\"command\":\"--version\",\"data\":{\"version\":\"0.3.8-dev\"},"
            "\"error\":null,\"meta\":{\"request_id\":\"\",\"instance_id\":\"inst-1\",\"project\":\"\","
            "\"duration_ms\":0},\"warnings\":[]}");
}

TEST(Envelope, FailureRetryableOnlyForTransport) {
  EnvelopeMeta meta;
  const JsonValue usage = gda::cli::model::failure_envelope("editor.status", ExitCode::kUsage, "bad",
                                                            false, std::string_view(), nullptr, meta);
  const JsonValue* error = usage.find("error");
  ASSERT_NE(error, nullptr);
  EXPECT_EQ(error->dump_compact(),
            "{\"code\":\"USAGE_ERROR\",\"message\":\"bad\",\"retryable\":false,\"request_sent\":false}");
  const JsonValue transport = gda::cli::model::failure_envelope(
      "editor.status", ExitCode::kTransport, "down", true, "retry", nullptr, meta);
  const JsonValue* transport_error = transport.find("error");
  ASSERT_NE(transport_error, nullptr);
  EXPECT_EQ(transport_error->find("retryable")->as_boolean(), true);
  EXPECT_EQ(transport_error->find("request_sent")->as_boolean(), true);
  EXPECT_EQ(transport_error->find("suggestion")->as_string(), "retry");
}

TEST(Envelope, NormalizeKeepsResidualKeysAsData) {
  JsonValue payload;
  std::string parse_error;
  ASSERT_TRUE(gda::cli::model::parse_json(
      "{\"schema_version\":1,\"ok\":true,\"extra\":1,\"other\":\"x\"}", payload, parse_error));
  EnvelopeMeta meta;
  const JsonValue normalized = gda::cli::model::normalize_envelope(payload, "editor.status", meta, true);
  EXPECT_EQ(normalized.find("data")->dump_compact(), "{\"extra\":1,\"other\":\"x\"}");
  EXPECT_EQ(normalized.find("command")->as_string(), "editor.status");
  EXPECT_EQ(normalized.find("schema_version")->as_number(), 1.0);
}

TEST(Envelope, NormalizeWrapsPlainPayloads) {
  EnvelopeMeta meta;
  const JsonValue success = gda::cli::model::normalize_envelope(JsonValue::string("payload"), "cmd", meta, true);
  EXPECT_EQ(success.find("data")->as_string(), "payload");
  const JsonValue failure = gda::cli::model::normalize_envelope(JsonValue::string("boom"), "cmd", meta, false);
  EXPECT_EQ(failure.find("ok")->as_boolean(), false);
  EXPECT_EQ(failure.find("error")->find("code")->as_string(), "TOOL_FAILURE");
  EXPECT_EQ(failure.find("error")->find("message")->as_string(), "boom");
}

TEST(Payload, ExtractsSingleTextPayload) {
  JsonValue envelope;
  std::string parse_error;
  ASSERT_TRUE(gda::cli::model::parse_json(
      "{\"id\":1,\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"{\\\"a\\\":1}\"}]}}", envelope, parse_error));
  ExtractResult result;
  std::string error;
  ASSERT_EQ(gda::cli::model::extract_payload(envelope, ExtractOptions{}, result, error), ExtractStatus::kOk) << error;
  EXPECT_EQ(result.display.dump_compact(), "{\"a\":1}");
  EXPECT_FALSE(result.tool_failed);
}

TEST(Payload, FlagsInnerErrorAsToolFailure) {
  JsonValue envelope;
  std::string parse_error;
  ASSERT_TRUE(gda::cli::model::parse_json(
      "{\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"{\\\"error\\\":{\\\"code\\\":\\\"E\\\"}}\"}]}}",
      envelope, parse_error));
  ExtractResult result;
  std::string error;
  ASSERT_EQ(gda::cli::model::extract_payload(envelope, ExtractOptions{}, result, error), ExtractStatus::kOk);
  EXPECT_TRUE(result.tool_failed);
}

TEST(Payload, ReportsRpcErrorWithFormattedMessage) {
  JsonValue envelope;
  std::string parse_error;
  ASSERT_TRUE(gda::cli::model::parse_json(
      "{\"error\":{\"code\":-32601,\"message\":\"missing method\",\"data\":{\"structured_error\":{\"code\":\"E_METHOD\"}}}}",
      envelope, parse_error));
  ExtractResult result;
  std::string error;
  ASSERT_EQ(gda::cli::model::extract_payload(envelope, ExtractOptions{}, result, error), ExtractStatus::kOk);
  EXPECT_TRUE(result.tool_failed);
  EXPECT_EQ(result.failure_message, "tool failure: missing method (code -32601; structured_error=E_METHOD)");
  EXPECT_EQ(result.display.dump_compact(),
            "{\"error\":{\"code\":-32601,\"message\":\"missing method\",\"data\":{\"structured_error\":{\"code\":\"E_METHOD\"}}}}");
}

TEST(Payload, RawRedactsImageBytes) {
  JsonValue envelope;
  std::string parse_error;
  ASSERT_TRUE(gda::cli::model::parse_json(
      "{\"result\":{\"content\":[{\"type\":\"image\",\"mimeType\":\"image/png\",\"data\":\"AAAA\"}]}}", envelope,
      parse_error));
  ExtractResult result;
  std::string error;
  ExtractOptions options;
  options.raw = true;
  ASSERT_EQ(gda::cli::model::extract_payload(envelope, options, result, error), ExtractStatus::kOk);
  EXPECT_NE(result.display.dump_compact().find("\"data\":\"<redacted 3 bytes>\""), std::string::npos);
}

TEST(Payload, RejectsInvalidBusinessPayload) {
  JsonValue envelope;
  std::string parse_error;
  ASSERT_TRUE(gda::cli::model::parse_json(
      "{\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"not json\"}]}}", envelope, parse_error));
  ExtractResult result;
  std::string error;
  EXPECT_EQ(gda::cli::model::extract_payload(envelope, ExtractOptions{}, result, error), ExtractStatus::kInvalidPayload);
  EXPECT_EQ(error, "the business payload is not valid JSON.");
}

TEST(Payload, RejectsMissingContent) {
  JsonValue envelope;
  std::string parse_error;
  ASSERT_TRUE(gda::cli::model::parse_json("{\"result\":{\"content\":[]}}", envelope, parse_error));
  ExtractResult result;
  std::string error;
  EXPECT_EQ(gda::cli::model::extract_payload(envelope, ExtractOptions{}, result, error), ExtractStatus::kMissingContent);
  EXPECT_EQ(error, "the response has no result.content entries.");
}

TEST(Payload, ProjectsResultsArray) {
  JsonValue envelope;
  std::string parse_error;
  ASSERT_TRUE(gda::cli::model::parse_json(
      "{\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"{\\\"results\\\":[{\\\"ok\\\":true}]}\"}]}}",
      envelope, parse_error));
  ExtractResult result;
  std::string error;
  ExtractOptions options;
  options.project_results = true;
  ASSERT_EQ(gda::cli::model::extract_payload(envelope, options, result, error), ExtractStatus::kOk);
  EXPECT_EQ(result.display.dump_compact(), "[{\"ok\":true}]");
}
