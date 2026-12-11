#include "runtime/game_bridge_input_validation.hpp"

#include <gtest/gtest.h>

using godot_autopilot::game_bridge_input_detail::mouse_button_index_is_valid;
using godot_autopilot::game_bridge_input_detail::sequence_should_complete;

TEST(GameInputContractTest, MouseButtonRangeIsOneToThree) {
  EXPECT_FALSE(mouse_button_index_is_valid(0));
  EXPECT_TRUE(mouse_button_index_is_valid(1));
  EXPECT_TRUE(mouse_button_index_is_valid(2));
  EXPECT_TRUE(mouse_button_index_is_valid(3));
  EXPECT_FALSE(mouse_button_index_is_valid(4));
  EXPECT_FALSE(mouse_button_index_is_valid(-1));
}

TEST(GameInputContractTest, FailedStepIsNeverCompleted) {
  EXPECT_FALSE(sequence_should_complete(true, 0, 2));
  EXPECT_FALSE(sequence_should_complete(true, 1, 2));
  EXPECT_FALSE(sequence_should_complete(true, 2, 2));
}

TEST(GameInputContractTest, CompletionRequiresAllStepsExecuted) {
  EXPECT_TRUE(sequence_should_complete(false, 2, 2));
  EXPECT_FALSE(sequence_should_complete(false, 1, 2));
  EXPECT_TRUE(sequence_should_complete(false, 0, 0));
}
