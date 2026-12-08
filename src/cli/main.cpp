#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <version.hpp>

#include "app/commands/context.hpp"
#include "app/commands/dispatch.hpp"
#include "model/envelope.hpp"
#include "model/exit_codes.hpp"
#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "model/version_output.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "platform/stdio.hpp"
#include "spec/command_spec.hpp"
#include "spec/command_tokens.hpp"
#include "spec/help.hpp"
#include "services/store/registry.hpp"
#include "services/update/apply.hpp"
#include "services/target/plugin_index.hpp"
#include "spec/parse_options.hpp"

namespace {

using gda::cli::model::EnvelopeMeta;
using gda::cli::model::ExitCode;
using gda::cli::model::JsonValue;

constexpr char kNotImplementedPrefix[] = "[gda] gda-cpp is under construction; ";

bool contains_token(const std::vector<std::string>& args, std::string_view token) {
  for (const std::string& entry : args) {
    if (entry == token) return true;
  }
  return false;
}

bool precheck_format(const std::vector<std::string>& args, std::string& error) {
  std::string value;
  bool has_format = false;
  for (std::size_t index = 0; index < args.size(); ++index) {
    const std::string& token = args[index];
    if (token == "--format") {
      if (index + 1 < args.size()) value = args[index + 1];
      has_format = true;
      break;
    }
    if (token.rfind("--format=", 0) == 0) {
      value = token.substr(9);
      has_format = true;
      break;
    }
  }
  if (!has_format) {
    for (const std::string& token : args) {
      if (token == "--json") {
        value = "json";
        has_format = true;
        break;
      }
    }
  }
  if (!has_format || value == "json") return true;
  error = "--format must be json, got: " + value + ". Use --export-format for trace exports.";
  return false;
}

int report_failure(std::string_view command, ExitCode code, const std::string& message,
                   const std::string& suggestion, bool pretty, const EnvelopeMeta& meta) {
  const JsonValue envelope =
      gda::cli::model::failure_envelope(command, code, message, false, suggestion, nullptr, meta);
  std::string text = gda::cli::model::render_json(envelope, pretty);
  text.push_back('\n');
  gda::cli::platform::write_stdout(text);
  std::string line = "[gda] ";
  line += message;
  line.push_back('\n');
  gda::cli::platform::write_stderr(line);
  return gda::cli::model::exit_value(code);
}

int report_usage_with_help(const std::string& message) {
  const int code = report_failure("", ExitCode::kUsage, message, std::string(), false, EnvelopeMeta());
  std::string help = gda::cli::spec::root_help_text();
  help.push_back('\n');
  gda::cli::platform::write_stderr(help);
  return code;
}

std::string join_tokens(const std::vector<std::string>& tokens) {
  std::string joined;
  for (std::size_t index = 0; index < tokens.size(); ++index) {
    if (index > 0) joined.push_back('.');
    joined += tokens[index];
  }
  return joined;
}

int report_group_usage(const std::vector<std::string>& tokens, const gda::cli::spec::ParseFailure& failure) {
  const int code = report_failure(join_tokens(tokens), ExitCode::kUsage, failure.message, failure.suggestion,
                                  false, EnvelopeMeta());
  if (!failure.suggestion.empty()) {
    std::string line = "[gda] suggestion: ";
    line += failure.suggestion;
    line.push_back('\n');
    gda::cli::platform::write_stderr(line);
  }
  std::vector<std::string> prefix;
  for (std::size_t index = 0; index < tokens.size() && index < 2; ++index) prefix.push_back(tokens[index]);
  bool found = false;
  const std::string help = gda::cli::spec::help_text_for_tokens(prefix, found);
  if (found) {
    std::string text = help;
    text.push_back('\n');
    gda::cli::platform::write_stderr(text);
  }
  return code;
}

int run_commands(const std::vector<std::string>& rest) {
  gda::cli::spec::OptionsView options;
  gda::cli::spec::ParseFailure failure;
  if (!gda::cli::spec::parse_global_options(rest, options, failure)) {
    return report_usage_with_help(failure.message);
  }
  if (options.boolean("--help")) {
    std::string help = gda::cli::spec::commands_help_text();
    help.push_back('\n');
    gda::cli::platform::write_stdout(help);
    return 0;
  }
  const bool pretty = options.boolean("--pretty");
  JsonValue manifest;
  std::string error;
  if (!gda::cli::model::parse_json(gda::cli::spec::manifest_json(), manifest, error)) {
    return report_failure("commands", ExitCode::kToolFailure, "cannot render the command manifest: " + error,
                          std::string(), pretty, EnvelopeMeta());
  }
  JsonValue envelope = gda::cli::model::success_envelope("commands", std::move(manifest), EnvelopeMeta(),
                                                         JsonValue::array());
  std::string text = gda::cli::model::render_json(envelope, pretty);
  text.push_back('\n');
  gda::cli::platform::write_stdout(text);
  return 0;
}

int not_implemented(const std::string& name) {
  std::string line = kNotImplementedPrefix;
  line += "\"";
  line += name;
  line += "\" is not implemented yet\n";
  gda::cli::platform::write_stderr(line);
  return 3;
}

std::string current_directory() {
  std::string cwd;
  std::string error;
  if (!gda::cli::platform::fs_current_directory(cwd, error)) return std::string(".");
  return cwd;
}

gda::cli::services::target::TargetContext build_target_context(const std::string& cli_home) {
  gda::cli::services::target::TargetContext context;
  context.find_by_id = [cli_home](std::string_view id, gda::cli::services::target::InstanceEntry& out) {
    gda::cli::services::store::RegistryEntry entry;
    if (!gda::cli::services::store::registry_find_by_id(cli_home, id, entry)) return false;
    out.id = entry.id;
    out.project = entry.project;
    out.port = entry.instance_port > 0 ? entry.instance_port : entry.port;
    out.pid = entry.pid;
    std::int64_t started = 0;
    if (gda::cli::platform::clock_parse_iso_millis(entry.started_at, started)) out.started_at = started;
    return true;
  };
  context.find_live_by_project = [cli_home](std::string_view project,
                                            gda::cli::services::target::InstanceEntry& out) {
    gda::cli::services::store::RegistryEntry entry;
    if (!gda::cli::services::store::registry_find_live_by_project(cli_home, project, entry)) return false;
    out.id = entry.id;
    out.project = entry.project;
    out.port = entry.instance_port > 0 ? entry.instance_port : entry.port;
    out.pid = entry.pid;
    std::int64_t started = 0;
    if (gda::cli::platform::clock_parse_iso_millis(entry.started_at, started)) out.started_at = started;
    return true;
  };
  return context;
}

std::string cli_home_path(const std::string& plugin_root) {
  std::string home;
  if (gda::cli::platform::env_get_non_empty("GODOT_AUTOPILOT_CLI_HOME", home)) {
    return gda::cli::platform::path_absolute(home);
  }
  return gda::cli::platform::path_join(plugin_root, "cli");
}

int run_group(const std::vector<std::string>& tokens, const std::vector<std::string>& rest) {
  std::string group = tokens[0];
  std::string sub = tokens.size() > 1 ? tokens[1] : std::string(gda::cli::spec::default_subcommand(group));
  std::size_t alias_words = 0;
  const gda::cli::spec::CommandSpec* alias = nullptr;
  if (!gda::cli::spec::is_group_name(group)) {
    alias = tokens.size() > 1 ? gda::cli::spec::find_alias(group + " " + sub, alias_words) : nullptr;
    if (alias == nullptr) alias = gda::cli::spec::find_alias(group, alias_words);
  }
  if (alias != nullptr) {
    group = std::string(alias->group);
    sub = std::string(alias->subcommand);
  }
  const std::string key = group + "." + sub;
  const gda::cli::spec::CommandSpec* command = gda::cli::spec::find_command(key);
  if (command == nullptr) {
    const std::string fallback = group + "." + std::string(gda::cli::spec::default_subcommand(group));
    command = gda::cli::spec::find_command(fallback);
  }
  if (command == nullptr) {
    gda::cli::spec::ParseFailure failure;
    failure.message = "no command spec for " + key;
    return report_group_usage(tokens, failure);
  }
  gda::cli::spec::OptionsView options;
  gda::cli::spec::ParseFailure failure;
  if (!gda::cli::spec::parse_options(*command, rest, options, failure)) {
    return report_group_usage(tokens, failure);
  }
  if (gda::cli::app::dispatch_supported(group)) {
    gda::cli::app::CommandContext context;
    context.options = &options;
    context.cwd = current_directory();
    context.plugin_root = gda::cli::services::target::plugin_index_root();
    context.cli_home = cli_home_path(context.plugin_root);
    context.targets = build_target_context(context.cli_home);
    context.pretty = options.boolean("--pretty");
    return gda::cli::app::dispatch_group(group, sub, options.positionals(), context);
  }
  return not_implemented(key);
}

int run_legacy(const std::vector<std::string>& args) {
  gda::cli::spec::OptionsView options;
  gda::cli::spec::ParseFailure failure;
  if (!gda::cli::spec::parse_global_options(args, options, failure)) {
    return report_usage_with_help(failure.message);
  }
  const bool pretty = options.boolean("--pretty");
  if (options.boolean("--help")) {
    std::string help = gda::cli::spec::root_help_text();
    help.push_back('\n');
    gda::cli::platform::write_stdout(help);
    return 0;
  }
  if (options.boolean("--version")) {
    return gda::cli::platform::write_stdout(gda::cli::model::version_envelope_line(GDA_VERSION)) ? 0 : 3;
  }
  if (options.positionals().empty()) return report_usage_with_help("missing command");
  const std::string name = options.positionals()[0];
  if (!gda::cli::spec::is_legacy_command(name)) {
    return report_usage_with_help("unknown command: " + name);
  }
  if (gda::cli::app::legacy_supported(name)) {
    gda::cli::app::CommandContext context;
    context.options = &options;
    context.cwd = current_directory();
    context.plugin_root = gda::cli::services::target::plugin_index_root();
    context.cli_home = cli_home_path(context.plugin_root);
    context.targets = build_target_context(context.cli_home);
    context.pretty = pretty;
    std::vector<std::string> positional(options.positionals().begin() + 1, options.positionals().end());
    return gda::cli::app::dispatch_legacy(name, positional, context);
  }
  {
    std::vector<std::string> positional(options.positionals().begin() + 1, options.positionals().end());
    std::string alias_text = name;
    std::size_t alias_words = 0;
    const gda::cli::spec::CommandSpec* alias = nullptr;
    if (!positional.empty()) {
      std::size_t two_words = 0;
      alias = gda::cli::spec::find_alias(name + " " + positional[0], two_words);
      if (alias != nullptr) {
        alias_text = name + " " + positional[0];
        alias_words = two_words;
      }
    }
    if (alias == nullptr) {
      std::size_t one_word = 0;
      alias = gda::cli::spec::find_alias(alias_text, one_word);
      if (alias != nullptr) alias_words = one_word;
    }
    if (alias != nullptr) {
      gda::cli::spec::OptionsView alias_options = options;
      alias_options.remove_leading_positionals(alias_words);
      gda::cli::app::CommandContext context;
      context.options = &alias_options;
      context.cwd = current_directory();
      context.plugin_root = gda::cli::services::target::plugin_index_root();
      context.cli_home = cli_home_path(context.plugin_root);
      context.targets = build_target_context(context.cli_home);
      context.pretty = pretty;
      std::vector<std::string> rest(positional.begin() + static_cast<std::ptrdiff_t>(alias_words - 1),
                                    positional.end());
      return gda::cli::app::dispatch_group(std::string(alias->group), std::string(alias->subcommand), rest,
                                           context);
    }
  }
  return not_implemented(name);
}

}  // namespace

int main(int argc, char** argv) {
  gda::cli::platform::configure_binary_stdio();
  gda::cli::platform::install_interrupt_handler();
  std::vector<std::string> args = gda::cli::platform::command_line_arguments(argc, argv);
  if (!args.empty()) args.erase(args.begin());

  if (!args.empty() && args[0] == "--apply-update") {
    gda::cli::services::update::ApplyFlags flags;
    std::string parse_error;
    std::vector<std::string> apply_args(args.begin() + 1, args.end());
    if (!gda::cli::services::update::parse_apply_flags(apply_args, flags, parse_error)) {
      gda::cli::platform::write_stderr("[gda] " + parse_error + "\n");
      return 2;
    }
    const std::string plugin_root = gda::cli::services::target::plugin_index_root();
    std::string executable;
    gda::cli::platform::process_executable_path(executable);
    return gda::cli::services::update::apply_update(flags, plugin_root, executable, 0);
  }

  {
    std::string executable;
    if (gda::cli::platform::process_executable_path(executable)) {
      gda::cli::services::update::cleanup_stale_new_files(executable);
    }
  }

  std::string format_error_text;
  if (!precheck_format(args, format_error_text)) {
    return report_failure("", ExitCode::kUsage, format_error_text, std::string(), false, EnvelopeMeta());
  }

  const gda::cli::spec::CommandTokens tokens = gda::cli::spec::extract_command_tokens(args);
  std::vector<std::string> rest;
  rest.reserve(args.size());
  for (std::size_t index = 0; index < args.size(); ++index) {
    bool is_token = false;
    for (const std::size_t position : tokens.indexes) {
      if (position == index) {
        is_token = true;
        break;
      }
    }
    if (!is_token) rest.push_back(args[index]);
  }

  if (!tokens.tokens.empty() && tokens.tokens[0] == "commands") return run_commands(rest);

  if (contains_token(args, "--help")) {
    bool found = false;
    std::string help = gda::cli::spec::help_text_for_tokens(tokens.tokens, found);
    if (!found) help = gda::cli::spec::root_help_text();
    help.push_back('\n');
    gda::cli::platform::write_stdout(help);
    return 0;
  }

  if (tokens.tokens.empty()) return run_legacy(args);
  if (gda::cli::spec::is_group_runner(tokens.tokens[0])) return run_group(tokens.tokens, rest);
  if (gda::cli::spec::is_group_name(tokens.tokens[0])) {
    const gda::cli::spec::CommandSpec* command = gda::cli::spec::resolve_command(tokens.tokens);
    if (command != nullptr) {
      gda::cli::spec::OptionsView options;
      gda::cli::spec::ParseFailure failure;
      if (!gda::cli::spec::parse_options(*command, rest, options, failure)) {
        return report_group_usage(tokens.tokens, failure);
      }
    }
  }
  return run_legacy(args);
}