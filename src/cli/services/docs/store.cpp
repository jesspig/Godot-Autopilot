#include "services/docs/store.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"
#include "services/crypto/sha256.hpp"

namespace gda {
namespace cli {
namespace services {
namespace docs {
namespace {

using gda::cli::model::JsonValue;

const JsonValue* member(const JsonValue& value, std::string_view key) {
  if (!value.is_object()) return nullptr;
  return value.find(key);
}

std::string string_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

double number_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_number()) return 0.0;
  return field->as_number();
}

bool parse_meta(const std::string& text, const std::string& key, DocsMeta& out) {
  JsonValue document;
  std::string error;
  if (!gda::cli::model::parse_json(text, document, error) || !document.is_object()) return false;
  if (static_cast<int>(number_member(document, "schema")) != 1) return false;
  if (string_member(document, "key") != key) return false;
  out = DocsMeta();
  out.key = key;
  const JsonValue* engine = member(document, "engine");
  if (engine == nullptr || !engine->is_object()) return false;
  out.engine.major = static_cast<int>(number_member(*engine, "major"));
  out.engine.minor = static_cast<int>(number_member(*engine, "minor"));
  out.engine.patch = static_cast<int>(number_member(*engine, "patch"));
  out.engine.status = string_member(*engine, "status");
  out.engine.full_name = string_member(*engine, "full_name");
  out.source_binary = string_member(document, "source_binary");
  out.synced_at = string_member(document, "synced_at");
  out.bytes = number_member(document, "bytes");
  out.sha256 = string_member(document, "sha256");
  return true;
}

std::string meta_text(const DocsMeta& meta) {
  JsonValue value = JsonValue::object();
  value.set("schema", JsonValue::number(meta.schema));
  value.set("key", JsonValue::string(meta.key));
  JsonValue engine = JsonValue::object();
  engine.set("major", JsonValue::number(meta.engine.major));
  engine.set("minor", JsonValue::number(meta.engine.minor));
  engine.set("patch", JsonValue::number(meta.engine.patch));
  engine.set("status", JsonValue::string(meta.engine.status));
  engine.set("full_name", JsonValue::string(meta.engine.full_name));
  value.set("engine", std::move(engine));
  value.set("source_binary", JsonValue::string(meta.source_binary));
  value.set("synced_at", JsonValue::string(meta.synced_at));
  value.set("bytes", JsonValue::number(meta.bytes));
  value.set("sha256", JsonValue::string(meta.sha256));
  return value.dump_pretty() + "\n";
}

bool write_atomic(const std::string& target, const std::string& content, std::string& error) {
  const std::string temp = target + "." + std::to_string(gda::cli::platform::process_current_pid()) + ".tmp";
  if (!gda::cli::platform::fs_write_file(temp, content, error)) return false;
  return gda::cli::platform::fs_replace_file(temp, target, error);
}

struct KeyParts {
  int major = 0;
  int minor = 0;
  std::string status;
};

KeyParts parse_key(std::string_view key) {
  KeyParts parts;
  const std::size_t dot = key.find('.');
  if (dot == std::string_view::npos) return parts;
  parts.major = std::atoi(std::string(key.substr(0, dot)).c_str());
  const std::size_t dash = key.find('-', dot + 1);
  parts.minor = std::atoi(std::string(key.substr(dot + 1, dash == std::string_view::npos ? std::string_view::npos
                                                                                        : dash - dot - 1)).c_str());
  parts.status = dash == std::string_view::npos ? "stable" : std::string(key.substr(dash + 1));
  return parts;
}

bool key_less(const std::string& left, const std::string& right) {
  const KeyParts a = parse_key(left);
  const KeyParts b = parse_key(right);
  if (a.major != b.major) return a.major < b.major;
  if (a.minor != b.minor) return a.minor < b.minor;
  return a.status < b.status;
}

}  // namespace

std::string docs_root(const std::string& plugin_root) {
  return gda::cli::platform::path_join(plugin_root, "docs");
}

bool valid_bucket_key(std::string_view key) {
  std::size_t index = 0;
  std::size_t digits = 0;
  while (index < key.size() && key[index] >= '0' && key[index] <= '9') {
    ++index;
    ++digits;
  }
  if (digits == 0 || index >= key.size() || key[index] != '.') return false;
  ++index;
  digits = 0;
  while (index < key.size() && key[index] >= '0' && key[index] <= '9') {
    ++index;
    ++digits;
  }
  if (digits == 0) return false;
  if (index == key.size()) return true;
  if (key[index] != '-') return false;
  ++index;
  if (index >= key.size()) return false;
  for (; index < key.size(); ++index) {
    const char ch = key[index];
    if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'))) return false;
  }
  return true;
}

std::string bucket_key(int major, int minor, std::string_view status) {
  const std::string base = std::to_string(major) + "." + std::to_string(minor);
  std::string normalized;
  for (const char ch : status) {
    if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) normalized.push_back(ch);
  }
  if (normalized.empty() || normalized == "stable") return base;
  return base + "-" + normalized;
}

std::string bucket_dir(const std::string& plugin_root, std::string_view key) {
  return gda::cli::platform::path_join(docs_root(plugin_root), std::string(key));
}

bool read_docs_meta(const std::string& plugin_root, std::string_view key, DocsMeta& out) {
  if (!valid_bucket_key(key)) return false;
  std::string text;
  std::string error;
  const std::string file = gda::cli::platform::path_join(bucket_dir(plugin_root, key), "meta.json");
  if (!gda::cli::platform::fs_read_file(file, text, error)) return false;
  return parse_meta(text, std::string(key), out);
}

bool read_docs_bucket(const std::string& plugin_root, std::string_view key, DocsBucket& out) {
  DocsMeta meta;
  if (!read_docs_meta(plugin_root, key, meta)) return false;
  const std::string dir = bucket_dir(plugin_root, key);
  const std::string api_path = gda::cli::platform::path_join(dir, "extension_api.json");
  std::string text;
  std::string error;
  if (!gda::cli::platform::fs_read_file(api_path, text, error)) return false;
  if (text.find_first_not_of(" \t\r\n") == std::string::npos) return false;
  out.key = std::string(key);
  out.dir = dir;
  out.api_path = api_path;
  out.meta_path = gda::cli::platform::path_join(dir, "meta.json");
  out.text = text;
  out.meta = meta;
  return true;
}

bool write_docs_bucket(const std::string& plugin_root, std::string_view key, std::string_view text,
                       const DocsMeta& meta, DocsMeta& out, std::string& error) {
  error.clear();
  if (!valid_bucket_key(key)) {
    error = "invalid engine key: " + std::string(key) + " (expected x.y or x.y-status)";
    return false;
  }
  const std::string dir = bucket_dir(plugin_root, key);
  if (!gda::cli::platform::fs_make_directories(dir, error)) return false;
  out = meta;
  out.schema = 1;
  out.key = std::string(key);
  out.bytes = static_cast<double>(text.size());
  out.sha256 = gda::cli::services::crypto::sha256_hex(text);
  if (!write_atomic(gda::cli::platform::path_join(dir, "extension_api.json"), std::string(text), error)) {
    return false;
  }
  return write_atomic(gda::cli::platform::path_join(dir, "meta.json"), meta_text(out), error);
}

std::vector<DocsBucketSummary> list_docs_buckets(const std::string& plugin_root) {
  std::vector<DocsBucketSummary> buckets;
  std::vector<std::string> entries;
  std::string error;
  if (!gda::cli::platform::fs_list_directory(docs_root(plugin_root), entries, error)) return buckets;
  for (const std::string& entry : entries) {
    if (!valid_bucket_key(entry)) continue;
    const std::string dir = bucket_dir(plugin_root, entry);
    if (!gda::cli::platform::fs_is_directory(dir)) continue;
    if (!gda::cli::platform::fs_exists(gda::cli::platform::path_join(dir, "extension_api.json"))) continue;
    DocsMeta meta;
    if (!read_docs_meta(plugin_root, entry, meta)) continue;
    DocsBucketSummary summary;
    summary.key = entry;
    summary.dir = dir;
    summary.meta = meta;
    buckets.push_back(summary);
  }
  std::sort(buckets.begin(), buckets.end(), [](const DocsBucketSummary& left, const DocsBucketSummary& right) {
    return key_less(left.key, right.key);
  });
  return buckets;
}

std::vector<std::string> clear_docs_buckets(const std::string& plugin_root,
                                            const std::vector<std::string>& keys) {
  std::vector<std::string> removed;
  std::vector<std::string> sorted = keys;
  std::sort(sorted.begin(), sorted.end());
  sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
  for (const std::string& key : sorted) {
    if (!valid_bucket_key(key)) continue;
    const std::string dir = bucket_dir(plugin_root, key);
    if (!gda::cli::platform::fs_is_directory(dir)) continue;
    std::string error;
    if (gda::cli::platform::fs_remove_tree(dir, error)) removed.push_back(key);
  }
  return removed;
}

}  // namespace docs
}  // namespace services
}  // namespace cli
}  // namespace gda
