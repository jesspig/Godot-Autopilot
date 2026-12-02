#include <gtest/gtest.h>

#include "util/json_value.hpp"

#include <cstdint>
#include <string>

#include "core/observability/trace_recorder.hpp"

namespace {

using godot_autopilot::TraceRecorder;

godot_autopilot::util::JsonValue parse(const std::string &text) {
  return godot_autopilot::util::JsonValue::Parse(text);
}

} // namespace

TEST(CodeQualityA7Test, StripsNumericSensitiveValue) {
  const std::string payload = R"({"token":1234567890,"name":"kept"})";
  const auto result = TraceRecorder::sanitize_args(payload, true);
  EXPECT_EQ(result.text.find("1234567890"), std::string::npos);
  EXPECT_NE(result.text.find("<stripped len=10>"), std::string::npos);
  EXPECT_NE(result.text.find("\"name\":\"kept\""), std::string::npos);
}

TEST(CodeQualityA7Test, StripsBooleanAndNullSensitiveValues) {
  const auto boolean = TraceRecorder::sanitize_args(R"({"secret":true})", true);
  EXPECT_EQ(boolean.text.find("true"), std::string::npos);
  EXPECT_NE(boolean.text.find("<stripped len=4>"), std::string::npos);
  const auto null_value =
      TraceRecorder::sanitize_args(R"({"api_key":null})", true);
  EXPECT_EQ(null_value.text.find("null"), std::string::npos);
  EXPECT_NE(null_value.text.find("<stripped len=4>"), std::string::npos);
}

TEST(CodeQualityA7Test, StripsObjectAndArraySensitiveValues) {
  const auto object =
      TraceRecorder::sanitize_args(R"({"password":{"inner":"hidden"}})",
                                   true);
  EXPECT_EQ(object.text.find("hidden"), std::string::npos);
  EXPECT_EQ(object.text.find("inner"), std::string::npos);
  EXPECT_NE(object.text.find("<stripped len=18>"), std::string::npos);

  const auto array =
      TraceRecorder::sanitize_args(R"({"credential":[1,2,3]})", true);
  EXPECT_EQ(array.text.find("[1,2,3]"), std::string::npos);
  EXPECT_NE(array.text.find("<stripped len=7>"), std::string::npos);
}

TEST(CodeQualityA7Test, RawModeKeepsAllValueTypes) {
  const std::string payload = R"({"token":12345,"password":{"a":1}})";
  const auto result = TraceRecorder::sanitize_args(payload, false);
  EXPECT_EQ(result.text, payload);
}


