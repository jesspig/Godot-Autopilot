#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "spec/command_spec.hpp"
#include "spec/command_tokens.hpp"
#include "spec/global_flags.hpp"
#include "spec/parse_options.hpp"

namespace {

using namespace gda::cli::spec;

struct ParseResult {
  bool ok = false;
  OptionsView options;
  ParseFailure failure;
};

ParseResult parse(const std::vector<std::string>& argv) {
  ParseResult result;
  result.ok = parse_global_options(argv, result.options, result.failure);
  return result;
}

struct CommandParseResult {
  bool ok = false;
  OptionsView options;
  ParseFailure failure;
};

CommandParseResult parse_command(const CommandSpec& spec, const std::vector<std::string>& argv) {
  CommandParseResult result;
  result.ok = parse_options(spec, argv, result.options, result.failure);
  return result;
}

TEST(ParseGlobal, AcceptsBothValueForms) {
  const ParseResult separated = parse({"--timeout", "5"});
  ASSERT_TRUE(separated.ok) << separated.failure.message;
  std::string text;
  ASSERT_TRUE(separated.options.text("--timeout", text));
  EXPECT_EQ(text, "5");

  const ParseResult joined = parse({"--timeout=7"});
  ASSERT_TRUE(joined.ok) << joined.failure.message;
  ASSERT_TRUE(joined.options.text("--timeout", text));
  EXPECT_EQ(text, "7");
  ASSERT_TRUE(joined.options.option_text("timeoutText", text));
  EXPECT_EQ(text, "7");
}

TEST(ParseGlobal, MapsTheJsonAliasToTheFormatKey) {
  const ParseResult result = parse({"--json"});
  ASSERT_TRUE(result.ok) << result.failure.message;
  std::string text;
  ASSERT_TRUE(result.options.option_text("formatText", text));
  EXPECT_EQ(text, "json");
  EXPECT_FALSE(result.options.has("--json"));
}

TEST(ParseGlobal, AccumulatesRepeatableFlags) {
  const ParseResult result = parse({"--tag", "alpha", "--tag", "beta"});
  ASSERT_TRUE(result.ok) << result.failure.message;
  const std::vector<std::string> values = result.options.texts("--tag");
  ASSERT_EQ(values.size(), 2u);
  EXPECT_EQ(values[0], "alpha");
  EXPECT_EQ(values[1], "beta");
  const std::vector<std::string> keyed = result.options.texts("tag");
  ASSERT_EQ(keyed.size(), 2u);
  EXPECT_EQ(keyed[1], "beta");
}

TEST(ParseGlobal, TreatsTokensAfterDoubleDashAsPositionals) {
  const ParseResult result = parse({"--", "--timeout"});
  ASSERT_TRUE(result.ok) << result.failure.message;
  ASSERT_EQ(result.options.positionals().size(), 1u);
  EXPECT_EQ(result.options.positionals()[0], "--timeout");
  EXPECT_FALSE(result.options.has("--timeout"));
}

TEST(ParseGlobal, ReportsUnknownOptionWithTheGlobalPrefix) {
  const ParseResult result = parse({"--nope"});
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.failure.message, "gda gda.options: unknown option --nope");
  EXPECT_EQ(result.failure.suggestion, "Run gda gda.options --help for valid arguments.");
}

TEST(ParseGlobal, ReportsTheRetiredPortFlag) {
  const ParseResult result = parse({"--port", "6505"});
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.failure.message, "gda gda.options: --port 不再支持；请使用 --id 或 --project");
}

TEST(ParseGlobal, ReportsMigrationMessages) {
  EXPECT_EQ(flag_migration_message("--direct"), "--direct has been renamed to gda tool call; use gda tool call instead.");
  EXPECT_EQ(flag_migration_message("--input"), "--input has been renamed to --confirm; use --confirm instead.");
  EXPECT_EQ(flag_migration_message("--async"), "--async has been renamed to gda job; use gda job instead.");
  EXPECT_EQ(flag_migration_message("--json"), "--json has been renamed to --format json; use --format json instead.");
  EXPECT_EQ(flag_migration_message("--legacy-output"), "--legacy-output has been renamed to --format json; use --format json instead.");
  EXPECT_EQ(flag_migration_message("--protocol"), "--protocol has been renamed to --socket; use --socket instead.");
}

TEST(ParseGlobal, RejectsDuplicateFlags) {
  const ParseResult result = parse({"--timeout", "1", "--timeout", "2"});
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.failure.message, "gda gda.options: option --timeout specified more than once");
}

TEST(ParseGlobal, RejectsDuplicateAliases) {
  const ParseResult result = parse({"--json", "--json"});
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.failure.message, "gda gda.options: option --json specified more than once");
}

TEST(ParseGlobal, RejectsBooleanValues) {
  const ParseResult result = parse({"--pretty=1"});
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.failure.message, "gda gda.options: boolean option --pretty does not take a value");
}

TEST(ParseGlobal, RejectsMissingValues) {
  const ParseResult missing = parse({"--timeout"});
  EXPECT_FALSE(missing.ok);
  EXPECT_EQ(missing.failure.message, "gda gda.options: option --timeout requires a value");

  const ParseResult swallowed = parse({"--timeout", "--pretty"});
  EXPECT_FALSE(swallowed.ok);
  EXPECT_EQ(swallowed.failure.message, "gda gda.options: option --timeout requires a value");
}

TEST(ParseGlobal, ConvertsNumberFlagsAndRejectsGarbage) {
  const ParseResult number = parse({"--generation", "3"});
  ASSERT_TRUE(number.ok) << number.failure.message;
  double value = 0.0;
  ASSERT_TRUE(number.options.number("--generation", value));
  EXPECT_DOUBLE_EQ(value, 3.0);

  const ParseResult garbage = parse({"--generation", "abc"});
  EXPECT_FALSE(garbage.ok);
  EXPECT_EQ(garbage.failure.message, "gda gda.options: option --generation requires a number, got: abc");
}

TEST(ParseGlobal, MapsFlagOptionKeys) {
  const ParseResult result = parse({"--force-stop", "--report-file", "out.json"});
  ASSERT_TRUE(result.ok) << result.failure.message;
  EXPECT_TRUE(result.options.option_boolean("force"));
  std::string text;
  ASSERT_TRUE(result.options.option_text("file", text));
  EXPECT_EQ(text, "out.json");
}

TEST(ParseCommand, RequiresARequiredPositional) {
  const CommandSpec* spec = find_command("tool.call");
  ASSERT_NE(spec, nullptr);
  const CommandParseResult result = parse_command(*spec, {});
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.failure.message, "gda tool.call: missing required argument <tool>");
}

TEST(ParseCommand, AcceptsRequiredPositionalsAndFlags) {
  const CommandSpec* spec = find_command("tool.call");
  ASSERT_NE(spec, nullptr);
  const CommandParseResult result = parse_command(*spec, {"res://x", "--args", "{}"});
  ASSERT_TRUE(result.ok) << result.failure.message;
  ASSERT_EQ(result.options.positionals().size(), 1u);
  EXPECT_EQ(result.options.positionals()[0], "res://x");
}

TEST(ParseCommand, RejectsTooManyPositionals) {
  const CommandSpec* spec = find_command("tool.categories");
  ASSERT_NE(spec, nullptr);
  const CommandParseResult result = parse_command(*spec, {"extra"});
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.failure.message, "gda tool.categories: too many positional arguments (expected at most 0, got 1)");
}

TEST(ParseCommand, ReportsConflictingOptions) {
  const std::string_view conflicts[] = {"--a"};
  const FlagSpec flags[] = {
      {"--a", FlagType::kBoolean, FlagScope::kCommand, "", nullptr, 0},
      {"--b", FlagType::kBoolean, FlagScope::kCommand, "", conflicts, 1},
  };
  const CommandSpec spec{"demo", "run", "", nullptr, 0, nullptr, 0, flags, 2, RiskLevel::kNone, false};
  const CommandParseResult result = parse_command(spec, {"--a", "--b"});
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(result.failure.message, "gda demo.run: option --b conflicts with --a");
}

TEST(CommandTokens, ExtractsPositionalsAndSkipsFlagValues) {
  const CommandTokens joined = extract_command_tokens({"--id", "p7", "editor", "status"});
  ASSERT_EQ(joined.tokens.size(), 2u);
  EXPECT_EQ(joined.tokens[0], "editor");
  EXPECT_EQ(joined.tokens[1], "status");

  const CommandTokens inline_value = extract_command_tokens({"--timeout=5", "tool", "call"});
  ASSERT_EQ(inline_value.tokens.size(), 2u);
  EXPECT_EQ(inline_value.tokens[0], "tool");

  const CommandTokens stopped = extract_command_tokens({"editor", "--", "status"});
  ASSERT_EQ(stopped.tokens.size(), 1u);
  EXPECT_EQ(stopped.tokens[0], "editor");
}

TEST(CommandTokens, ResolvesGroupsAndAliases) {
  EXPECT_NE(resolve_command({"tool", "call"}), nullptr);
  ASSERT_NE(resolve_command({"ping"}), nullptr);
  EXPECT_EQ(command_path(*resolve_command({"ping"})), "editor.ping");
  ASSERT_NE(resolve_command({"skills", "list"}), nullptr);
  EXPECT_EQ(command_path(*resolve_command({"skills", "list"})), "skills.list");
  EXPECT_EQ(resolve_command({"nosuchgroup"}), nullptr);
}

TEST(CommandTokens, PublishesGroupDispatchTables) {
  EXPECT_TRUE(is_group_runner("editor"));
  EXPECT_TRUE(is_group_runner("monitor"));
  EXPECT_FALSE(is_group_runner("docs"));
  EXPECT_EQ(default_subcommand("editor"), "status");
  EXPECT_EQ(default_subcommand("docs"), "");
  EXPECT_TRUE(is_legacy_command("stop"));
  EXPECT_FALSE(is_legacy_command("editor"));
  EXPECT_EQ(global_flag_count(), 60u);
}

}  // namespace
