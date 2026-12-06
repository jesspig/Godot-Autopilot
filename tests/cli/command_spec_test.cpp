#include <gtest/gtest.h>

#include <string>
#include <string_view>

#include "spec/command_spec.hpp"
#include "spec/command_tables.hpp"

namespace {

using gda::cli::spec::AliasSpec;
using gda::cli::spec::CommandSpec;
using gda::cli::spec::FlagType;
using gda::cli::spec::RiskLevel;

}  // namespace

TEST(CommandSpec, FrozenSurfaceCounts) {
  EXPECT_EQ(gda::cli::spec::command_count(), 112u);
  EXPECT_EQ(gda::cli::spec::manifest_command_count(), 112u);
  EXPECT_EQ(gda::cli::spec::kGroupCount, 20u);
  EXPECT_EQ(gda::cli::spec::kAliasCount, 25u);
}

TEST(CommandSpec, EveryCommandHasPathAndInvoke) {
  for (std::size_t index = 0; index < gda::cli::spec::command_count(); ++index) {
    const CommandSpec& spec = gda::cli::spec::command_at(index);
    const std::string path = gda::cli::spec::command_path(spec);
    EXPECT_EQ(path, std::string(spec.group) + "." + std::string(spec.subcommand));
    EXPECT_EQ(gda::cli::spec::command_invoke(spec), std::string("gda ") + std::string(spec.group) + " " + std::string(spec.subcommand));
    EXPECT_EQ(gda::cli::spec::command_action(spec), "gcp." + path);
    EXPECT_FALSE(spec.description.empty());
    EXPECT_NE(gda::cli::spec::find_command(path), nullptr);
  }
}

TEST(CommandSpec, FindCommandMatchesFrozenFacts) {
  const CommandSpec* cache_clear = gda::cli::spec::find_command("cache.clear");
  ASSERT_NE(cache_clear, nullptr);
  EXPECT_EQ(cache_clear->risk, RiskLevel::kHigh);
  EXPECT_EQ(cache_clear->flag_count, 1u);
  EXPECT_EQ(cache_clear->flags[0].name, "--force-clear");
  EXPECT_EQ(cache_clear->flags[0].type, FlagType::kBoolean);

  const CommandSpec* tool_call = gda::cli::spec::find_command("tool.call");
  ASSERT_NE(tool_call, nullptr);
  EXPECT_EQ(tool_call->positional_count, 1u);
  EXPECT_EQ(tool_call->positional[0].name, "tool");
  EXPECT_TRUE(tool_call->positional[0].required);

  EXPECT_EQ(gda::cli::spec::find_command("nope.nothing"), nullptr);
  EXPECT_EQ(gda::cli::spec::find_command("cache"), nullptr);
}

TEST(CommandSpec, AliasTargetsResolve) {
  for (std::size_t index = 0; index < gda::cli::spec::kAliasCount; ++index) {
    const AliasSpec& alias = gda::cli::spec::kAliases[index];
    EXPECT_NE(gda::cli::spec::find_command(alias.to), nullptr) << alias.from;
    EXPECT_FALSE(alias.from.empty());
  }
}

TEST(CommandSpec, GroupCommandCountsSumToTotal) {
  std::size_t total = 0;
  for (std::size_t index = 0; index < gda::cli::spec::kGroupCount; ++index) {
    total += gda::cli::spec::group_command_count(gda::cli::spec::kGroups[index].name);
  }
  EXPECT_EQ(total, gda::cli::spec::command_count());
  EXPECT_EQ(gda::cli::spec::find_group("editor") != nullptr, true);
  EXPECT_EQ(gda::cli::spec::find_group("nope") == nullptr, true);
}

TEST(CommandSpec, ManifestShapeIsFrozen) {
  const std::string manifest = gda::cli::spec::manifest_json();
  EXPECT_EQ(manifest.find("{\"schema_version\":1"), 0u);
  EXPECT_NE(manifest.find("\"generated_by\":\"cli/src/command-spec.ts\""), std::string::npos);
  EXPECT_NE(manifest.find("\"group_count\":20"), std::string::npos);
  EXPECT_NE(manifest.find("\"command_count\":112"), std::string::npos);
  EXPECT_EQ(manifest.back(), '}');
  EXPECT_EQ(manifest.find('\n'), std::string::npos);
  EXPECT_NE(manifest.find("\"conflictsWith\":[\"--args-file\"]"), std::string::npos);
  EXPECT_NE(manifest.find("\"code\":130"), std::string::npos);
}
