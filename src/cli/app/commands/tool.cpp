#include "app/commands/tool.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "app/catalog.hpp"
#include "app/commands/helpers.hpp"
#include "app/native.hpp"
#include "app/output.hpp"
#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

constexpr char kNoEndpoint[] =
    "no native IPC endpoint is available; pass --socket or --id from 'gda editor list'.";

struct LoadedCatalog {
  std::vector<CatalogEntry> tools;
  std::string source;
  std::string hash;
};

struct CatalogFailure {
  bool failed = false;
  std::string message;
  std::string suggestion;
  int exit_code = 2;
  bool request_sent = false;
};

bool load_catalog(const CommandContext& context, LoadedCatalog& out, CatalogFailure& failure) {
  const spec::OptionsView& options = *context.options;
  if (options.option_boolean("offline")) {
    CatalogDocument document;
    std::string error;
    if (!read_offline_catalog(context.cli_home, document, error)) {
      failure.failed = true;
      failure.message = error;
      return false;
    }
    out.tools = document.tools;
    out.source = "offline";
    out.hash = document.hash;
    return true;
  }
  const target::TargetResult resolution =
      target::resolve_native_target(selector_from(options), context.targets, context.cwd, context.plugin_root);
  if (!resolution.ok) {
    failure.failed = true;
    failure.message = resolution.failure.message;
    failure.suggestion = resolution.failure.suggestion;
    failure.exit_code = resolution.failure.exit_code;
    return false;
  }
  if (!resolution.target.has_endpoint) {
    failure.failed = true;
    failure.message = kNoEndpoint;
    return false;
  }
  const NativeCall call = native_call(resolution.target.endpoint, "catalog.list", {{"limit", "4096"}},
                                      native_identity(resolution.target), request_timeout_millis(options));
  if (!call.ok) {
    if (has_offline_catalog(context.cli_home)) {
      CatalogDocument document;
      std::string error;
      if (read_offline_catalog(context.cli_home, document, error)) {
        out.tools = document.tools;
        out.source = "offline";
        out.hash = document.hash;
        return true;
      }
    }
    failure.failed = true;
    failure.message = call.message;
    failure.suggestion = call.suggestion;
    failure.exit_code = 2;
    failure.request_sent = call.request_sent;
    return false;
  }
  std::vector<CatalogEntry> parsed;
  parse_catalog_entries(call.result, parsed);
  CatalogDocument document;
  std::string error;
  write_offline_catalog(context.cli_home, parsed, document, error);
  out.tools = parsed;
  out.source = "live";
  out.hash = document.hash;
  return true;
}

CatalogQuery query_from(const CommandContext& context) {
  CatalogQuery query;
  context.options->option_text("category", query.category);
  std::string tags;
  if (context.options->option_text("tagsText", tags)) query.tags = split_tags(tags);
  return query;
}

}  // namespace

int tool_list(const CommandContext& context) {
  LoadedCatalog catalog;
  CatalogFailure failure;
  if (!load_catalog(context, catalog, failure)) {
    return report_failure(context, "tool.list", failure.message, failure.suggestion, failure.exit_code,
                          failure.request_sent, true);
  }
  CatalogQuery query = query_from(context);
  const std::vector<CatalogEntry> entries = filter_catalog_entries(catalog.tools, query);
  std::vector<std::string> names;
  for (const CatalogEntry& entry : entries) {
    if (!is_protocol_tool(entry.name)) names.push_back(entry.name);
  }
  JsonValue payload = JsonValue::object();
  payload.set("tools", string_array(names));
  payload.set("total", JsonValue::number(static_cast<double>(names.size())));
  payload.set("source", JsonValue::string(catalog.source));
  payload.set("hash", JsonValue::string(catalog.hash));
  write_payload(context, std::move(payload), "tool.list", true);
  return 0;
}

int tool_categories(const CommandContext& context) {
  LoadedCatalog catalog;
  CatalogFailure failure;
  if (!load_catalog(context, catalog, failure)) {
    return report_failure(context, "tool.categories", failure.message, failure.suggestion, failure.exit_code,
                          failure.request_sent, true);
  }
  JsonValue payload = JsonValue::object();
  payload.set("categories", string_array(catalog_categories(catalog.tools)));
  payload.set("source", JsonValue::string(catalog.source));
  payload.set("hash", JsonValue::string(catalog.hash));
  write_payload(context, std::move(payload), "tool.categories", true);
  return 0;
}

int tool_search(const CommandContext& context, const std::vector<std::string>& positional) {
  if (positional.size() > 1) {
    return report_failure(context, "tool.search", "tool search takes at most one [query] argument.",
                          std::string(), 3, false, true);
  }
  LoadedCatalog catalog;
  CatalogFailure failure;
  if (!load_catalog(context, catalog, failure)) {
    return report_failure(context, "tool.search", failure.message, failure.suggestion, failure.exit_code,
                          failure.request_sent, true);
  }
  if (positional.empty()) {
    JsonValue payload = JsonValue::object();
    payload.set("categories", string_array(catalog_categories(catalog.tools)));
    payload.set("source", JsonValue::string(catalog.source));
    payload.set("hash", JsonValue::string(catalog.hash));
    write_payload(context, std::move(payload), "tool.search", true);
    return 0;
  }
  CatalogQuery query = query_from(context);
  query.text = positional[0];
  query.limit = 64;
  const std::vector<CatalogEntry> entries = filter_catalog_entries(catalog.tools, query);
  JsonValue results = JsonValue::array();
  for (std::size_t index = 0; index < entries.size(); ++index) {
    const CatalogEntry& entry = entries[index];
    if (is_protocol_tool(entry.name)) continue;
    JsonValue item = JsonValue::object();
    item.set("name", JsonValue::string(entry.name));
    item.set("score", JsonValue::number(static_cast<double>(entries.size() - index)));
    item.set("description", JsonValue::string(entry.description));
    item.set("category", JsonValue::string(entry.category));
    results.push(std::move(item));
  }
  JsonValue payload = JsonValue::object();
  payload.set("results", std::move(results));
  payload.set("source", JsonValue::string(catalog.source));
  payload.set("hash", JsonValue::string(catalog.hash));
  write_payload(context, std::move(payload), "tool.search", true);
  return 0;
}

int tool_describe(const CommandContext& context, const std::vector<std::string>& positional) {
  if (positional.size() != 1) {
    return report_failure(context, "tool.describe", "tool describe requires exactly one <tool> argument.",
                          std::string(), 3, false, true);
  }
  LoadedCatalog catalog;
  CatalogFailure failure;
  if (!load_catalog(context, catalog, failure)) {
    return report_failure(context, "tool.describe", failure.message, failure.suggestion, failure.exit_code,
                          failure.request_sent, true);
  }
  const CatalogEntry* found = nullptr;
  for (const CatalogEntry& entry : catalog.tools) {
    if (entry.name == positional[0]) {
      found = &entry;
      break;
    }
    if (std::find(entry.aliases.begin(), entry.aliases.end(), positional[0]) != entry.aliases.end()) {
      found = &entry;
      break;
    }
  }
  JsonValue payload = JsonValue::object();
  if (found == nullptr) {
    payload.set("found", JsonValue::boolean(false));
    payload.set("name", JsonValue::string(positional[0]));
    payload.set("source", JsonValue::string(catalog.source));
    payload.set("hash", JsonValue::string(catalog.hash));
    write_payload(context, std::move(payload), "tool.describe", true);
    return 0;
  }
  payload.set("found", JsonValue::boolean(true));
  JsonValue entry = catalog_entry_json(*found);
  for (const JsonValue::Member& member : entry.members()) payload.set(member.first, member.second);
  payload.set("source", JsonValue::string(catalog.source));
  payload.set("hash", JsonValue::string(catalog.hash));
  write_payload(context, std::move(payload), "tool.describe", true);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
