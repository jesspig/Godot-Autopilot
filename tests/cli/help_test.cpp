#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "spec/command_spec.hpp"
#include <version.hpp>

#include "spec/help.hpp"

namespace {

using namespace gda::cli::spec;

bool contains(const std::string& text, const std::string& needle) {
  return text.find(needle) != std::string::npos;
}

std::size_t count_lines_starting_with(const std::string& text, const std::string& prefix) {
  std::size_t count = 0;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t end = text.find('\n', start);
    const std::string line = end == std::string::npos ? text.substr(start) : text.substr(start, end - start);
    if (line.rfind(prefix, 0) == 0) ++count;
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return count;
}

}  // namespace

TEST(HelpRoot, PublishesEverySection) {
  const std::string text = root_help_text();
  EXPECT_TRUE(contains(text, "gda " + std::string(GDA_VERSION) + " — Godot Autopilot CLI"));
  EXPECT_TRUE(contains(text, "Usage:\n  gda [global options] <command> [args...]"));
  EXPECT_TRUE(contains(text, "\nGlobal options:\n"));
  EXPECT_TRUE(contains(text, "  --format <json>  Machine output format; --json is the compatibility alias"));
  EXPECT_TRUE(contains(text, "\nDomains:\n"));
  EXPECT_TRUE(contains(text, "\nExit codes:\n"));
  EXPECT_FALSE(text.empty());
  EXPECT_NE(text.back(), '\n');
}

TEST(HelpRoot, ListsTwentyOneTopLevelEntriesAndTwentyDomains) {
  const std::string text = root_help_text();
  const std::size_t commands_begin = text.find("Commands:\n");
  const std::size_t options_begin = text.find("\nGlobal options:");
  ASSERT_NE(commands_begin, std::string::npos);
  ASSERT_NE(options_begin, std::string::npos);
  const std::string commands = text.substr(commands_begin, options_begin - commands_begin);
  EXPECT_EQ(count_lines_starting_with(commands, "  "), 21u);

  const std::size_t domains_begin = text.find("Domains:\n");
  const std::size_t exit_begin = text.find("\nExit codes:");
  ASSERT_NE(domains_begin, std::string::npos);
  ASSERT_NE(exit_begin, std::string::npos);
  const std::string domains = text.substr(domains_begin, exit_begin - domains_begin);
  EXPECT_EQ(count_lines_starting_with(domains, "  "), 20u);
}

TEST(HelpLeaf, DescribesUsageFlagsRiskAndExamples) {
  const CommandSpec* spec = find_command("tool.call");
  ASSERT_NE(spec, nullptr);
  const std::string text = leaf_help_text(*spec);
  EXPECT_TRUE(contains(text, "gda tool.call — Call any canonical tool"));
  EXPECT_TRUE(contains(text, "Usage:\n  gda tool call <tool> [flags]"));
  EXPECT_TRUE(contains(text, "Subcommand: call\nGroup: tool\nInvoke: gda tool call\nTools: tool_call\nAction: gcp.tool.call"));
  EXPECT_TRUE(contains(text, "Arguments:\n  <tool>  Tool name\n"));
  EXPECT_TRUE(contains(text, "\nFlags for tool.call:\n  --args <text>  Arguments as JSON (conflicts: --args-file)\n"));
  EXPECT_TRUE(contains(text, "Output: gda.result.v1 (envelope)\nRisk: high\nLong running: no"));
  EXPECT_TRUE(contains(text, "Examples:\n  gda tool call  Example invocation"));
  EXPECT_NE(text.back(), '\n');
}

TEST(HelpGroup, ListsSubcommandsAndHint) {
  bool found = false;
  const std::string text = group_help_text("editor", found);
  ASSERT_TRUE(found);
  EXPECT_TRUE(contains(text, "gda editor — Editor and instance lifecycle"));
  EXPECT_TRUE(contains(text, "Usage:\n  gda editor <subcommand> [args...]"));
  EXPECT_TRUE(contains(text, "  status       Show native editor status"));
  EXPECT_TRUE(contains(text, "Run gda editor <subcommand> --help for details."));

  bool missing = true;
  EXPECT_TRUE(group_help_text("nosuchgroup", missing).empty());
  EXPECT_FALSE(missing);
}

TEST(HelpCommands, DescribesManifestCommand) {
  const std::string text = commands_help_text();
  EXPECT_TRUE(contains(text, "gda commands — Inspect the declarative command manifest"));
  EXPECT_TRUE(contains(text, "Usage:\n  gda commands --json"));
  EXPECT_TRUE(contains(text, "Domains:\n"));
  EXPECT_EQ(count_lines_starting_with(text, "  editor"), 1u);
  EXPECT_NE(text.back(), '\n');
}

TEST(HelpTokens, ResolvesLeafGroupAndSpecialCommands) {
  bool found = false;
  EXPECT_TRUE(contains(help_text_for_tokens({"tool", "call"}, found), "gda tool.call"));
  EXPECT_TRUE(found);
  EXPECT_TRUE(contains(help_text_for_tokens({"editor"}, found), "gda editor — "));
  EXPECT_TRUE(found);
  EXPECT_TRUE(contains(help_text_for_tokens({"commands"}, found), "gda commands — "));
  EXPECT_TRUE(found);
  EXPECT_TRUE(help_text_for_tokens({"nosuch"}, found).empty());
  EXPECT_FALSE(found);
}

TEST(HelpCompletion, SuggestsDomainsSubcommandsAndFlags) {
  const std::vector<std::string> domains = completion_candidates({});
  EXPECT_FALSE(domains.empty());
  EXPECT_TRUE(std::find(domains.begin(), domains.end(), "editor") != domains.end());
  EXPECT_TRUE(std::find(domains.begin(), domains.end(), "commands") != domains.end());

  const std::vector<std::string> filtered = completion_candidates({"ed"});
  EXPECT_EQ(filtered.size(), 1u);
  EXPECT_EQ(filtered[0], "editor");

  const std::vector<std::string> leaves = completion_candidates({"editor"});
  EXPECT_TRUE(std::find(leaves.begin(), leaves.end(), "status") != leaves.end());

  const std::vector<std::string> flags = completion_candidates({"--pre"});
  ASSERT_FALSE(flags.empty());
  EXPECT_EQ(flags[0], "--pretty");

  const std::vector<std::string> spec_flags = completion_candidates({"tool", "call", "--"});
  EXPECT_TRUE(std::find(spec_flags.begin(), spec_flags.end(), "--args") != spec_flags.end());
  EXPECT_TRUE(std::find(spec_flags.begin(), spec_flags.end(), "--id") != spec_flags.end());
}
