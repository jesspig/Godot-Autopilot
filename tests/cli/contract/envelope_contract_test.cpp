#include <gtest/gtest.h>

#include <string>

#include "model/envelope.hpp"
#include "model/exit_codes.hpp"
#include "model/json_parse.hpp"
#include "model/json_value.hpp"

using gda::cli::model::EnvelopeMeta;
using gda::cli::model::ExitCode;
using gda::cli::model::JsonValue;

TEST(EnvelopeContract, CompactSuccessBytesAreFrozen) {
  EnvelopeMeta meta;
  JsonValue data = JsonValue::object();
  data.set("version", JsonValue::string("0.3.8-dev"));
  const JsonValue envelope =
      gda::cli::model::success_envelope("--version", std::move(data), meta, JsonValue::array());
  const std::string bytes = gda::cli::model::render_json(envelope, false);
  EXPECT_EQ(bytes,
            "{\"schema_version\":1,\"ok\":true,\"command\":\"--version\",\"data\":{\"version\":\"0.3.8-dev\"},"
            "\"error\":null,\"meta\":{\"request_id\":\"\",\"instance_id\":\"\",\"project\":\"\","
            "\"duration_ms\":0},\"warnings\":[]}");
  EXPECT_EQ(bytes.find('\r'), std::string::npos);
  EXPECT_EQ(bytes.find('\n'), std::string::npos);
}

TEST(EnvelopeContract, PrettySuccessBytesAreFrozen) {
  EnvelopeMeta meta;
  const JsonValue envelope =
      gda::cli::model::success_envelope("editor.list", JsonValue::array(), meta, JsonValue::array());
  EXPECT_EQ(gda::cli::model::render_json(envelope, true),
            "{\n  \"schema_version\": 1,\n  \"ok\": true,\n  \"command\": \"editor.list\",\n"
            "  \"data\": [],\n  \"error\": null,\n  \"meta\": {\n    \"request_id\": \"\",\n"
            "    \"instance_id\": \"\",\n    \"project\": \"\",\n    \"duration_ms\": 0\n  },\n"
            "  \"warnings\": []\n}");
}

TEST(EnvelopeContract, TransportFailureBytesAreFrozen) {
  EnvelopeMeta meta;
  const JsonValue envelope = gda::cli::model::failure_envelope(
      "editor.status", ExitCode::kTransport, "no running Godot Autopilot instance", false, "start the editor",
      nullptr, meta);
  EXPECT_EQ(gda::cli::model::render_json(envelope, false),
            "{\"schema_version\":1,\"ok\":false,\"command\":\"editor.status\",\"data\":null,"
            "\"error\":{\"code\":\"TRANSPORT_FAILURE\",\"message\":\"no running Godot Autopilot instance\","
            "\"retryable\":true,\"request_sent\":false,\"suggestion\":\"start the editor\"},"
            "\"meta\":{\"request_id\":\"\",\"instance_id\":\"\",\"project\":\"\",\"duration_ms\":0},"
            "\"warnings\":[]}");
}

TEST(EnvelopeContract, HardcodedFallbackParses) {
  JsonValue parsed;
  std::string error;
  EXPECT_TRUE(gda::cli::model::parse_json(gda::cli::model::hardcoded_failure_envelope(), parsed, error)) << error;
  EXPECT_EQ(parsed.find("ok")->as_boolean(), false);
}
