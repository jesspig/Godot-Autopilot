#include "tools/domains/os/os_process_timeout.hpp"
#include "util/error_util.hpp"

#include <gtest/gtest.h>

using godot_autopilot::os_ops_detail::termination_detail;
using godot_autopilot::util::engine_error_json;

TEST(OsProcessTimeoutTest, ConfirmedTerminationSaysTerminated) {
  EXPECT_NE(termination_detail(true).find("terminated"), std::string::npos);
  EXPECT_EQ(termination_detail(true).find("not confirmed"), std::string::npos);
}

TEST(OsProcessTimeoutTest, UnconfirmedTerminationDoesNotClaimTerminated) {
  const std::string detail = termination_detail(false);
  EXPECT_NE(detail.find("not confirmed"), std::string::npos);
  EXPECT_EQ(detail.find("it was terminated"), std::string::npos);
}

TEST(OsEngineErrorTest, FailureCarriesEngineCodeAndNoSuccessResult) {
  const godot_autopilot::util::JsonValue error =
      engine_error_json(7, "kill_os_process");
  EXPECT_NE(error.Find("error"), nullptr);
  EXPECT_EQ(error.Find("result"), nullptr);
  const godot_autopilot::util::JsonValue *code = error.Find("engine_error_code");
  ASSERT_NE(code, nullptr);
  EXPECT_EQ(code->GetInt(), 7);
  const godot_autopilot::util::JsonValue *details =
      error.Find("structured_error");
  ASSERT_NE(details, nullptr);
  const godot_autopilot::util::JsonValue *structured_code =
      details->Find("engine_error_code");
  ASSERT_NE(structured_code, nullptr);
  EXPECT_EQ(structured_code->GetInt(), 7);
}
