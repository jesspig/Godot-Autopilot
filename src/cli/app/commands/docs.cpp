#include "app/commands/docs.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/docs/engine.hpp"
#include "services/docs/search.hpp"
#include "services/docs/store.hpp"
#include "services/store/registry.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

namespace docs = gda::cli::services::docs;
namespace store = gda::cli::services::store;

constexpr int kExportTimeoutMillis = 120000;

JsonValue version_json(const docs::ApiHeader& version) {
  JsonValue value = JsonValue::object();
  value.set("major", JsonValue::number(version.major));
  value.set("minor", JsonValue::number(version.minor));
  value.set("patch", JsonValue::number(version.patch));
  value.set("status", JsonValue::string(version.status));
  if (version.has_full_name) value.set("fullName", JsonValue::string(version.full_name));
  return value;
}

JsonValue engine_json(const docs::EngineResolution& engine) {
  JsonValue value = JsonValue::object();
  value.set("key", JsonValue::string(engine.key));
  value.set("source", JsonValue::string(engine.source));
  value.set("binary", JsonValue::string(engine.binary));
  value.set("version", version_json(engine.version));
  return value;
}

JsonValue cache_json(const std::string& status, const std::string& path, const std::string& synced_at,
                     const std::string& generated_by, bool verified) {
  JsonValue value = JsonValue::object();
  value.set("status", JsonValue::string(status));
  value.set("path", JsonValue::string(path));
  value.set("synced_at", JsonValue::string(synced_at));
  value.set("generated_by", JsonValue::string(generated_by));
  value.set("verified", JsonValue::boolean(verified));
  return value;
}

JsonValue error_object(const std::string& message) { return JsonValue::string(message); }

std::string project_path(const CommandContext& context) {
  std::string project;
  if (context.options->option_text("project", project) && !project.empty()) {
    return gda::cli::platform::path_absolute(project);
  }
  return context.cwd;
}

bool parse_limit_option(const spec::OptionsView& options, int& limit, std::string& error) {
  limit = 20;
  std::string text;
  if (!options.option_text("limitText", text) || text.empty()) return true;
  for (const char ch : text) {
    if (ch < '0' || ch > '9') {
      error = "--limit must be an integer in 1-200, got: " + text;
      return false;
    }
  }
  const int value = std::atoi(text.c_str());
  if (!docs::parse_limit(value, limit)) {
    error = "--limit must be an integer in 1-200, got: " + text;
    return false;
  }
  return true;
}

struct LoadedDocs {
  docs::EngineResolution engine;
  docs::ApiIndex index;
  JsonValue cache;
  bool ok = false;
};

bool load_docs(const CommandContext& context, LoadedDocs& out, std::string& error, std::string& suggestion) {
  error.clear();
  suggestion.clear();
  std::string docs_file;
  if (context.options->option_text("docsFile", docs_file) && !docs_file.empty()) {
    if (!docs::load_external_docs(docs_file, out.index, error)) return false;
    out.engine.key = "external";
    out.engine.source = "external";
    out.cache = cache_json("external", gda::cli::platform::path_absolute(docs_file), std::string(),
                           out.index.header.has_full_name ? out.index.header.full_name : std::string(), false);
    out.ok = true;
    return true;
  }
  std::string godot;
  context.options->option_text("godot", godot);
  if (!docs::resolve_engine(godot, project_path(context), context.plugin_root, out.engine, error)) {
    suggestion = "Pass --godot <path> to a Godot executable that matches the project.";
    return false;
  }
  docs::DocsBucket bucket;
  if (docs::read_docs_bucket(context.plugin_root, out.engine.key, bucket) &&
      docs::parse_dump(bucket.text, out.index, error)) {
    out.cache = cache_json("fresh", bucket.api_path, bucket.meta.synced_at,
                           bucket.meta.engine.full_name, true);
    out.ok = true;
    return true;
  }
  if (out.engine.binary.empty()) {
    error = "no cached docs for engine " + out.engine.key + " and no Godot binary is available to export them";
    return false;
  }
  std::string text;
  if (!docs::export_docs(out.engine.binary, project_path(context), kExportTimeoutMillis, text, error)) {
    return false;
  }
  if (!docs::parse_dump(text, out.index, error)) return false;
  docs::DocsMeta meta;
  meta.engine.major = out.index.header.major;
  meta.engine.minor = out.index.header.minor;
  meta.engine.patch = out.index.header.patch;
  meta.engine.status = out.index.header.status;
  meta.engine.full_name = out.index.header.full_name;
  meta.source_binary = out.engine.binary;
  meta.synced_at = gda::cli::platform::clock_format_iso_millis(gda::cli::platform::clock_now_millis());
  docs::DocsMeta written;
  std::string write_error;
  docs::write_docs_bucket(context.plugin_root, out.engine.key, text, meta, written, write_error);
  out.cache = cache_json("auto-exported",
                         gda::cli::platform::path_join(docs::bucket_dir(context.plugin_root, out.engine.key),
                                                       "extension_api.json"),
                         written.synced_at, out.index.header.full_name, true);
  out.ok = true;
  return true;
}

JsonValue members_json(const std::vector<docs::ClassMember>& members) {
  JsonValue array = JsonValue::array();
  for (const docs::ClassMember& member : members) {
    JsonValue item = JsonValue::object();
    item.set("kind", JsonValue::string(std::string(docs::kind_name(member.entry.kind))));
    item.set("className", JsonValue::string(member.entry.class_name));
    item.set("name", JsonValue::string(member.entry.name));
    item.set("signature", JsonValue::string(member.entry.signature));
    item.set("summary", JsonValue::string(member.entry.summary));
    item.set("section", JsonValue::string(member.section));
    array.push(std::move(item));
  }
  return array;
}

JsonValue class_members_json(const docs::ApiClass& cls) {
  JsonValue array = JsonValue::array();
  for (const docs::ClassMember& member : docs::class_members(cls)) {
    JsonValue item = JsonValue::object();
    item.set("kind", JsonValue::string(std::string(docs::kind_name(member.entry.kind))));
    item.set("className", JsonValue::string(member.entry.class_name));
    item.set("name", JsonValue::string(member.entry.name));
    item.set("signature", JsonValue::string(member.entry.signature));
    item.set("summary", JsonValue::string(member.entry.summary));
    item.set("section", JsonValue::string(member.section));
    array.push(std::move(item));
  }
  return array;
}

}  // namespace

int docs_status(const CommandContext& context) {
  const std::string project = project_path(context);
  docs::ApiHeader pin;
  const bool has_pin = docs::read_project_pin(project, pin);
  docs::EngineResolution resolution;
  std::string resolution_error;
  std::string godot;
  context.options->option_text("godot", godot);
  const bool resolved = docs::resolve_engine(godot, project, context.plugin_root, resolution, resolution_error);
  bool live = false;
  store::RegistryData registry;
  std::string registry_error;
  if (store::registry_load(context.cli_home, registry, registry_error) == store::RegistryStatus::kOk) {
    const std::string key = store::registry_project_key(project);
    for (const store::RegistryEntry& entry : registry.instances) {
      if (entry.project.empty() || store::registry_project_key(entry.project) != key) continue;
      if (entry.pid <= 0 || !gda::cli::platform::process_is_alive(entry.pid)) continue;
      live = true;
      break;
    }
  }
  JsonValue payload = JsonValue::object();
  JsonValue project_json = JsonValue::object();
  project_json.set("path", JsonValue::string(project));
  project_json.set("pinned",
                   has_pin ? JsonValue::string(std::to_string(pin.major) + "." + std::to_string(pin.minor))
                           : JsonValue::null_value());
  payload.set("project", std::move(project_json));
  payload.set("live", JsonValue::boolean(live));
  if (resolved) {
    payload.set("resolved", engine_json(resolution));
    payload.set("resolution_error", JsonValue::null_value());
  } else {
    payload.set("resolved", JsonValue::null_value());
    payload.set("resolution_error", error_object(resolution_error));
  }
  if (resolved) {
    docs::DocsMeta meta;
    if (docs::read_docs_meta(context.plugin_root, resolution.key, meta)) {
      JsonValue cache = JsonValue::object();
      cache.set("exists", JsonValue::boolean(true));
      cache.set("path", JsonValue::string(
                            gda::cli::platform::path_join(docs::bucket_dir(context.plugin_root, resolution.key),
                                                          "extension_api.json")));
      cache.set("generated_by", JsonValue::string(meta.engine.full_name));
      cache.set("stale", JsonValue::boolean(meta.engine.major != resolution.version.major ||
                                            meta.engine.minor != resolution.version.minor));
      cache.set("next_query_will_export", JsonValue::boolean(false));
      payload.set("cache", std::move(cache));
    } else {
      JsonValue cache = JsonValue::object();
      cache.set("exists", JsonValue::boolean(false));
      cache.set("path", JsonValue::string(
                            gda::cli::platform::path_join(docs::bucket_dir(context.plugin_root, resolution.key),
                                                          "extension_api.json")));
      cache.set("generated_by", JsonValue::string(""));
      cache.set("stale", JsonValue::boolean(true));
      cache.set("next_query_will_export", JsonValue::boolean(!resolution.binary.empty()));
      payload.set("cache", std::move(cache));
    }
  } else {
    payload.set("cache", JsonValue::null_value());
  }
  JsonValue buckets = JsonValue::array();
  for (const docs::DocsBucketSummary& bucket : docs::list_docs_buckets(context.plugin_root)) {
    JsonValue item = JsonValue::object();
    item.set("key", JsonValue::string(bucket.key));
    JsonValue engine = JsonValue::object();
    engine.set("major", JsonValue::number(bucket.meta.engine.major));
    engine.set("minor", JsonValue::number(bucket.meta.engine.minor));
    engine.set("patch", JsonValue::number(bucket.meta.engine.patch));
    engine.set("status", JsonValue::string(bucket.meta.engine.status));
    engine.set("full_name", JsonValue::string(bucket.meta.engine.full_name));
    item.set("engine", std::move(engine));
    item.set("source_binary", JsonValue::string(bucket.meta.source_binary));
    item.set("synced_at", JsonValue::string(bucket.meta.synced_at));
    item.set("bytes", JsonValue::number(bucket.meta.bytes));
    buckets.push(item);
  }
  payload.set("buckets", std::move(buckets));
  write_payload(context, std::move(payload), "docs", true);
  return 0;
}

int docs_sync(const CommandContext& context) {
  const std::string project = project_path(context);
  docs::EngineResolution engine;
  std::string error;
  std::string godot;
  context.options->option_text("godot", godot);
  if (!docs::resolve_engine(godot, project, context.plugin_root, engine, error)) {
    return report_failure(context, "docs", error,
                          "Pass --godot <path> to a Godot executable that matches the project.", 2, false,
                          false);
  }
  std::string binary = engine.binary;
  if (binary.empty()) {
    error = "no Godot binary is available to export the docs for engine " + engine.key;
    return report_failure(context, "docs", error,
                          "Pass --godot <path> to a Godot executable that matches the project.", 2, false,
                          false);
  }
  std::string text;
  if (!docs::export_docs(binary, project, kExportTimeoutMillis, text, error)) {
    return report_failure(context, "docs", error, std::string(), 2, false, false);
  }
  docs::ApiIndex index;
  if (!docs::parse_dump(text, index, error)) {
    return report_failure(context, "docs", error, std::string(), 2, false, false);
  }
  docs::DocsMeta meta;
  meta.engine.major = index.header.major;
  meta.engine.minor = index.header.minor;
  meta.engine.patch = index.header.patch;
  meta.engine.status = index.header.status;
  meta.engine.full_name = index.header.full_name;
  meta.source_binary = binary;
  meta.synced_at = gda::cli::platform::clock_format_iso_millis(gda::cli::platform::clock_now_millis());
  docs::DocsMeta written;
  std::string write_error;
  if (!docs::write_docs_bucket(context.plugin_root, engine.key, text, meta, written, write_error)) {
    return report_failure(context, "docs", write_error, std::string(), 2, false, false);
  }
  JsonValue payload = JsonValue::object();
  payload.set("ok", JsonValue::boolean(true));
  payload.set("engine", engine_json(engine));
  JsonValue cache = JsonValue::object();
  cache.set("status", JsonValue::string("synced"));
  cache.set("path", JsonValue::string(gda::cli::platform::path_join(
                            docs::bucket_dir(context.plugin_root, engine.key), "extension_api.json")));
  cache.set("synced_at", JsonValue::string(written.synced_at));
  cache.set("generated_by", JsonValue::string(index.header.full_name));
  cache.set("bytes", JsonValue::number(written.bytes));
  payload.set("cache", std::move(cache));
  payload.set("bytes", JsonValue::number(written.bytes));
  write_payload(context, std::move(payload), "docs", true);
  return 0;
}

int docs_search(const CommandContext& context, const std::vector<std::string>& positional) {
  if (positional.empty() || positional[0].empty()) {
    return report_failure(context, "docs", "docs search requires a query", std::string(), 3, false, false);
  }
  std::string error;
  std::string suggestion;
  LoadedDocs loaded;
  if (!load_docs(context, loaded, error, suggestion)) {
    return report_failure(context, "docs", error, suggestion, 2, false, false);
  }
  int limit = 20;
  if (!parse_limit_option(*context.options, limit, error)) {
    return report_failure(context, "docs", error, std::string(), 3, false, false);
  }
  std::string kind;
  context.options->option_text("kind", kind);
  if (!kind.empty()) {
    docs::EntryKind parsed = docs::EntryKind::kClass;
    if (!docs::parse_kind(kind, parsed)) {
      return report_failure(context, "docs",
                            "--kind must be one of class, method, property, signal, enum, constant, utility; "
                            "got: " + kind,
                            std::string(), 3, false, false);
    }
  }
  std::string class_filter;
  context.options->option_text("classFilter", class_filter);
  const docs::SearchResult result =
      docs::search_docs(loaded.index, positional[0], class_filter, kind, limit);
  JsonValue payload = JsonValue::object();
  payload.set("engine", engine_json(loaded.engine));
  payload.set("cache", loaded.cache);
  JsonValue results = JsonValue::array();
  for (const docs::SearchHit& hit : result.results) {
    JsonValue item = JsonValue::object();
    item.set("kind", JsonValue::string(std::string(docs::kind_name(hit.entry.kind))));
    item.set("className", JsonValue::string(hit.entry.class_name));
    item.set("name", JsonValue::string(hit.entry.name));
    item.set("signature", JsonValue::string(hit.entry.signature));
    item.set("summary", JsonValue::string(hit.entry.summary));
    item.set("score", JsonValue::number(hit.score));
    results.push(std::move(item));
  }
  payload.set("results", std::move(results));
  payload.set("total", JsonValue::number(result.total));
  if (result.total == 0) {
    payload.set("suggestion",
                JsonValue::string("Run 'gda docs class <name>' for a known class, or widen the query."));
  }
  write_payload(context, std::move(payload), "docs", true);
  return result.total == 0 ? 1 : 0;
}

int docs_class(const CommandContext& context, const std::vector<std::string>& positional) {
  if (positional.empty() || positional[0].empty()) {
    return report_failure(context, "docs", "docs class requires a class name", std::string(), 3, false, false);
  }
  std::string section;
  context.options->option_text("section", section);
  if (!section.empty()) {
    std::string parsed;
    if (!docs::parse_section(section, parsed)) {
      return report_failure(context, "docs",
                            "--section must be brief, description, methods, properties, signals, enums, "
                            "constants, operators, constructors, or all; got: " + section,
                            std::string(), 3, false, false);
    }
  }
  std::string error;
  std::string suggestion;
  LoadedDocs loaded;
  if (!load_docs(context, loaded, error, suggestion)) {
    return report_failure(context, "docs", error, suggestion, 2, false, false);
  }
  const docs::ApiClass* cls = docs::get_api_class(loaded.index, positional[0]);
  if (cls == nullptr) {
    return report_failure(context, "docs", "class not found: " + positional[0],
                          "Run 'gda docs search <name>' to find the class, or pass --docs-file for an "
                          "external dump.",
                          1, false, false);
  }
  JsonValue view = JsonValue::object();
  view.set("name", JsonValue::string(cls->name));
  view.set("inherits", JsonValue::string(cls->inherits));
  view.set("api_type", JsonValue::string(cls->api_type));
  view.set("brief", JsonValue::string(cls->brief));
  view.set("description", JsonValue::string(cls->description));
  JsonValue counts = JsonValue::object();
  counts.set("methods", JsonValue::number(static_cast<double>(cls->methods.size())));
  counts.set("properties", JsonValue::number(static_cast<double>(cls->properties.size())));
  counts.set("signals", JsonValue::number(static_cast<double>(cls->signals.size())));
  counts.set("enums", JsonValue::number(static_cast<double>(cls->enums.size())));
  counts.set("constants", JsonValue::number(static_cast<double>(cls->constants.size())));
  counts.set("operators", JsonValue::number(static_cast<double>(cls->operators.size())));
  counts.set("constructors", JsonValue::number(static_cast<double>(cls->constructors.size())));
  view.set("counts", std::move(counts));
  std::string member_filter;
  const bool has_member = context.options->option_text("member", member_filter) && !member_filter.empty();
  const bool full = context.options->boolean("--full") || context.options->boolean("full");
  if (has_member) {
    const std::string needle = member_filter;
    std::string lowered = needle;
    for (char& ch : lowered) {
      if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    JsonValue members = JsonValue::array();
    for (const docs::ClassMember& member : docs::class_members(*cls)) {
      std::string name = member.entry.name;
      std::string signature = member.entry.signature;
      for (char& ch : name) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
      }
      for (char& ch : signature) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
      }
      if (name.find(lowered) == std::string::npos && signature.find(lowered) == std::string::npos) continue;
      JsonValue item = JsonValue::object();
      item.set("kind", JsonValue::string(std::string(docs::kind_name(member.entry.kind))));
      item.set("className", JsonValue::string(member.entry.class_name));
      item.set("name", JsonValue::string(member.entry.name));
      item.set("signature", JsonValue::string(member.entry.signature));
      item.set("summary", JsonValue::string(member.entry.summary));
      item.set("section", JsonValue::string(member.section));
      members.push(std::move(item));
    }
    view.set("members", std::move(members));
  } else if (full || section == "all") {
    JsonValue sections = JsonValue::object();
    sections.set("methods", class_members_json(*cls));
    view.set("sections", std::move(sections));
  } else if (!section.empty()) {
    JsonValue sections = JsonValue::object();
    if (section == "brief") {
      sections.set("brief", JsonValue::string(cls->brief));
    } else if (section == "description") {
      sections.set("description", JsonValue::string(cls->description));
    } else {
      sections.set(section, class_members_json(*cls));
    }
    view.set("sections", std::move(sections));
  }
  JsonValue payload = JsonValue::object();
  payload.set("engine", engine_json(loaded.engine));
  payload.set("cache", loaded.cache);
  payload.set("class", std::move(view));
  write_payload(context, std::move(payload), "docs", true);
  return 0;
}

int docs_member(const CommandContext& context, const std::vector<std::string>& positional) {
  if (positional.size() < 2 || positional[0].empty() || positional[1].empty()) {
    return report_failure(context, "docs", "docs member requires a class name and a member name",
                          std::string(), 3, false, false);
  }
  std::string error;
  std::string suggestion;
  LoadedDocs loaded;
  if (!load_docs(context, loaded, error, suggestion)) {
    return report_failure(context, "docs", error, suggestion, 2, false, false);
  }
  std::string kind;
  context.options->option_text("kind", kind);
  bool class_found = false;
  const std::vector<docs::ClassMember> matches =
      docs::resolve_member(loaded.index, positional[0], positional[1], kind, class_found);
  if (!class_found) {
    return report_failure(context, "docs", "class not found: " + positional[0],
                          "Run 'gda docs search <name>' to find the class, or pass --docs-file for an "
                          "external dump.",
                          1, false, false);
  }
  JsonValue payload = JsonValue::object();
  payload.set("engine", engine_json(loaded.engine));
  payload.set("cache", loaded.cache);
  payload.set("matches", members_json(matches));
  payload.set("total", JsonValue::number(static_cast<double>(matches.size())));
  if (matches.empty()) {
    payload.set("suggestion",
                JsonValue::string("Run 'gda docs class <name> --member <text>' to list near matches."));
  }
  write_payload(context, std::move(payload), "docs", true);
  return matches.empty() ? 1 : 0;
}

int docs_clear(const CommandContext& context) {
  std::string engine_key;
  const bool has_engine = context.options->option_text("engine", engine_key) && !engine_key.empty();
  const bool all = context.options->option_boolean("--all-buckets") ||
                   context.options->option_boolean("allBuckets") || context.options->option_boolean("all");
  const bool force = context.options->option_boolean("--force-clear") ||
                     context.options->option_boolean("force");
  if (has_engine && all) {
    return report_failure(context, "docs", "docs clear accepts either --engine <x.y> or --all, not both",
                          std::string(), 3, false, false);
  }
  if (all && !force) {
    return report_failure(context, "docs", "docs clear --all requires --force-clear", std::string(), 3, false,
                          false);
  }
  std::vector<std::string> keys;
  if (has_engine) {
    if (!docs::valid_bucket_key(engine_key)) {
      return report_failure(context, "docs",
                            "--engine must be x.y or x.y-status (for example 4.7 or 4.8-dev), got: " +
                                engine_key,
                            std::string(), 3, false, false);
    }
    keys.push_back(engine_key);
  } else if (all) {
    for (const docs::DocsBucketSummary& bucket : docs::list_docs_buckets(context.plugin_root)) {
      keys.push_back(bucket.key);
    }
  } else {
    return report_failure(context, "docs", "docs clear requires --engine <x.y> or --all-buckets --force-clear",
                          std::string(), 3, false, false);
  }
  const std::vector<std::string> removed = docs::clear_docs_buckets(context.plugin_root, keys);
  JsonValue payload = JsonValue::object();
  payload.set("ok", JsonValue::boolean(true));
  JsonValue removed_json = JsonValue::array();
  for (const std::string& key : removed) removed_json.push(JsonValue::string(key));
  payload.set("removed", std::move(removed_json));
  JsonValue remaining = JsonValue::array();
  for (const docs::DocsBucketSummary& bucket : docs::list_docs_buckets(context.plugin_root)) {
    remaining.push(JsonValue::string(bucket.key));
  }
  payload.set("remaining", std::move(remaining));
  write_payload(context, std::move(payload), "docs", true);
  return 0;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
