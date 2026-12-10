#include "tools/base/domain_hooks.hpp"
#include "tools/domains/debugger/debugger_ops.hpp"

#include <gtest/gtest.h>

using godot_autopilot::debugger_ops::ready_diagnosis;
using godot_autopilot::debugger_ops::SessionReadiness;

TEST(ReadyDiagnosisTest, NoAttemptsYetIsHandshakeWindow) {
  SessionReadiness state;
  EXPECT_STREQ(ready_diagnosis(state), "pending/negotiating");
}

TEST(ReadyDiagnosisTest, ReadyWithoutScene) {
  SessionReadiness state;
  state.extension_responded = true;
  state.ready = true;
  EXPECT_STREQ(ready_diagnosis(state), "scene_not_ready");
}

TEST(ReadyDiagnosisTest, ReadyWithScene) {
  SessionReadiness state;
  state.extension_responded = true;
  state.ready = true;
  state.scene_ready = true;
  EXPECT_STREQ(ready_diagnosis(state), "ready");
}

TEST(ReadyDiagnosisTest, RespondedWithoutReady) {
  SessionReadiness state;
  state.extension_responded = true;
  EXPECT_STREQ(ready_diagnosis(state), "ready_lost");
}

TEST(ReadyDiagnosisTest, HandshakeWindowIsPendingNotExtensionMissing) {
  SessionReadiness state;
  state.hello_attempts = 1;
  EXPECT_STREQ(ready_diagnosis(state), "pending/negotiating");
  state.hello_attempts = 31;
  EXPECT_STREQ(ready_diagnosis(state), "pending/negotiating");
}

TEST(ReadyDiagnosisTest, HandshakeTimeoutStillReportsExtensionNotLoaded) {
  SessionReadiness state;
  state.hello_attempts = 32;
  EXPECT_STREQ(ready_diagnosis(state), "extension_not_loaded");
}

TEST(ReadyDiagnosisTest, DomainHooksShareHandshakeWindowSemantics) {
  using godot_autopilot::domain_hooks::SessionReadinessView;
  SessionReadinessView state;
  state.hello_attempts = 3;
  EXPECT_STREQ(godot_autopilot::domain_hooks::ready_diagnosis(state),
               "pending/negotiating");
  state.hello_attempts = 32;
  EXPECT_STREQ(godot_autopilot::domain_hooks::ready_diagnosis(state),
               "extension_not_loaded");
}
