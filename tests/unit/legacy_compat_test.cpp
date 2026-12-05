#include "core/storage/legacy_store.hpp"
#include "support/test_temp.hpp"

#include <gtest/gtest.h>

#include "util/json_value.hpp"

#include <string>

using godot_autopilot::LegacyStore;

namespace {

const char *kPrimaryJson = "{\"port\": 9600, \"show_time\": true}";
const char *kLegacyJson =
    "{\"port\": 9527, \"allow\": \"code_execute\", \"show_time\": false}";

} // namespace

TEST(LegacyFallbackTest, NewPathValueSuppressesLegacyFallback) {
  EXPECT_FALSE(LegacyStore::should_fallback_to_legacy(true, true));
  EXPECT_FALSE(LegacyStore::should_fallback_to_legacy(true, false));

  godot_autopilot::util::JsonValue value;
  bool from_legacy = true;
  std::string error;
  ASSERT_TRUE(LegacyStore::select_config_value(kPrimaryJson, kLegacyJson,
                                               "port", value, from_legacy,
                                               error));
  EXPECT_TRUE(error.empty());
  EXPECT_FALSE(from_legacy);
  ASSERT_TRUE(value.IsInt());
  EXPECT_EQ(value.GetInt(), 9600);
}

TEST(LegacyFallbackTest, MissingNewPathValueFallsBackToLegacyValue) {
  EXPECT_TRUE(LegacyStore::should_fallback_to_legacy(false, true));
  EXPECT_FALSE(LegacyStore::should_fallback_to_legacy(false, false));

  godot_autopilot::util::JsonValue value;
  bool from_legacy = false;
  std::string error;
  ASSERT_TRUE(LegacyStore::select_config_value("{\"show_time\": true}",
                                               kLegacyJson, "port", value,
                                               from_legacy, error));
  EXPECT_TRUE(error.empty());
  EXPECT_TRUE(from_legacy);
  ASSERT_TRUE(value.IsInt());
  EXPECT_EQ(value.GetInt(), 9527);
}

TEST(LegacyFallbackTest, LegacyFallbackAppliesToEveryConfigKey) {
  godot_autopilot::util::JsonValue value;
  bool from_legacy = false;
  std::string error;
  ASSERT_TRUE(LegacyStore::select_config_value("", kLegacyJson, "allow",
                                               value, from_legacy, error));
  EXPECT_TRUE(from_legacy);
  ASSERT_TRUE(value.IsString());
  EXPECT_EQ(value.GetString(), "code_execute");

  from_legacy = false;
  ASSERT_TRUE(LegacyStore::select_config_value("", kLegacyJson, "show_time",
                                               value, from_legacy, error));
  EXPECT_TRUE(from_legacy);
  ASSERT_TRUE(value.IsBool());
  EXPECT_FALSE(value.GetBool());
}

TEST(LegacyFallbackTest, ValueMissingInBothPathsIsNotFound) {
  godot_autopilot::util::JsonValue value;
  bool from_legacy = true;
  std::string error;
  EXPECT_FALSE(LegacyStore::select_config_value(kPrimaryJson, kLegacyJson,
                                                "desensitize", value,
                                                from_legacy, error));
  EXPECT_TRUE(error.empty());
  EXPECT_FALSE(from_legacy);
}

TEST(LegacyFallbackTest, UnparsablePrimaryFallsBackAndReportsError) {
  godot_autopilot::util::JsonValue value;
  bool from_legacy = false;
  std::string error;
  ASSERT_TRUE(LegacyStore::select_config_value("{not json", kLegacyJson,
                                               "port", value, from_legacy,
                                               error));
  EXPECT_FALSE(error.empty());
  EXPECT_TRUE(from_legacy);
  ASSERT_TRUE(value.IsInt());
  EXPECT_EQ(value.GetInt(), 9527);
}

TEST(LegacyFallbackTest, UnparsableBothPathsReportErrorAndNoValue) {
  godot_autopilot::util::JsonValue value;
  bool from_legacy = true;
  std::string error;
  EXPECT_FALSE(LegacyStore::select_config_value("{not json", "[1,2]",
                                                "port", value, from_legacy,
                                                error));
  EXPECT_FALSE(error.empty());
  EXPECT_FALSE(from_legacy);
}

