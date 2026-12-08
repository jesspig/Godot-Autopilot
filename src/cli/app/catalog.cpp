#include "app/catalog.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "model/json_parse.hpp"
#include "model/json_text.hpp"
#include "platform/platform.hpp"
#include "platform/process.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

constexpr int kCatalogSchemaVersion = 1;

const JsonValue* member(const JsonValue& value, std::string_view key) {
  if (!value.is_object()) return nullptr;
  return value.find(key);
}

std::string string_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_string()) return std::string();
  return field->as_string();
}

bool bool_member(const JsonValue& value, std::string_view key) {
  const JsonValue* field = member(value, key);
  return field != nullptr && field->is_boolean() && field->as_boolean();
}

std::vector<std::string> string_array_member(const JsonValue& value, std::string_view key) {
  std::vector<std::string> out;
  const JsonValue* field = member(value, key);
  if (field == nullptr || !field->is_array()) return out;
  for (const JsonValue& item : field->items()) {
    if (item.is_string()) out.push_back(item.as_string());
  }
  return out;
}

std::string lower(std::string_view text) {
  std::string out(text);
  for (char& ch : out) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return out;
}

std::uint32_t fnv1a32(std::string_view text) {
  std::uint32_t hash = 0x811C9DC5u;
  std::size_t index = 0;
  while (index < text.size()) {
    const unsigned char lead = static_cast<unsigned char>(text[index]);
    std::uint32_t unit = lead;
    std::size_t width = 1;
    if ((lead & 0x80u) == 0) {
      width = 1;
    } else if ((lead & 0xE0u) == 0xC0u && index + 1 < text.size()) {
      unit = ((lead & 0x1Fu) << 6) | (static_cast<unsigned char>(text[index + 1]) & 0x3Fu);
      width = 2;
    } else if ((lead & 0xF0u) == 0xE0u && index + 2 < text.size()) {
      unit = ((lead & 0x0Fu) << 12) | ((static_cast<unsigned char>(text[index + 1]) & 0x3Fu) << 6) |
             (static_cast<unsigned char>(text[index + 2]) & 0x3Fu);
      width = 3;
    } else if ((lead & 0xF8u) == 0xF0u && index + 3 < text.size()) {
      const std::uint32_t code = ((lead & 0x07u) << 18) |
                                 ((static_cast<unsigned char>(text[index + 1]) & 0x3Fu) << 12) |
                                 ((static_cast<unsigned char>(text[index + 2]) & 0x3Fu) << 6) |
                                 (static_cast<unsigned char>(text[index + 3]) & 0x3Fu);
      const std::uint32_t adjusted = code - 0x10000u;
      unit = 0xD800u + (adjusted >> 10);
      index += width;
      hash ^= unit;
      hash *= 0x01000193u;
      unit = 0xDC00u + (adjusted & 0x3FFu);
      hash ^= unit;
      hash *= 0x01000193u;
      continue;
    }
    hash ^= unit;
    hash *= 0x01000193u;
    index += width;
  }
  return hash;
}

std::string hex8(std::uint32_t value) {
  constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  for (int shift = 28; shift >= 0; shift -= 4) out.push_back(kDigits[(value >> shift) & 0xF]);
  return out;
}

std::string canonical_catalog(const std::vector<CatalogEntry>& tools) {
  std::vector<CatalogEntry> sorted = tools;
  std::sort(sorted.begin(), sorted.end(), [](const CatalogEntry& left, const CatalogEntry& right) {
    return left.name < right.name;
  });
  std::string text = "[";
  for (std::size_t index = 0; index < sorted.size(); ++index) {
    if (index > 0) text.push_back(',');
    CatalogEntry entry = sorted[index];
    std::sort(entry.tags.begin(), entry.tags.end());
    std::sort(entry.aliases.begin(), entry.aliases.end());
    text += "{\"name\":";
    gda::cli::json::append_string(text, entry.name);
    text += ",\"description\":";
    gda::cli::json::append_string(text, entry.description);
    text += ",\"category\":";
    gda::cli::json::append_string(text, entry.category);
    text += ",\"tags\":[";
    for (std::size_t tag = 0; tag < entry.tags.size(); ++tag) {
      if (tag > 0) text.push_back(',');
      gda::cli::json::append_string(text, entry.tags[tag]);
    }
    text += "],\"aliases\":[";
    for (std::size_t alias = 0; alias < entry.aliases.size(); ++alias) {
      if (alias > 0) text.push_back(',');
      gda::cli::json::append_string(text, entry.aliases[alias]);
    }
    text += "],\"mutating\":";
    text += entry.mutating ? "true" : "false";
    text += ",\"high_risk\":";
    text += entry.high_risk ? "true" : "false";
    text += "}";
  }
  text += "]";
  return text;
}

}  // namespace

bool parse_catalog_entries(const JsonValue& value, std::vector<CatalogEntry>& out) {
  out.clear();
  if (!value.is_array()) return false;
  for (const JsonValue& item : value.items()) {
    if (!item.is_object()) continue;
    const std::string name = string_member(item, "name");
    if (name.empty()) continue;
    CatalogEntry entry;
    entry.name = name;
    entry.description = string_member(item, "description");
    entry.category = string_member(item, "category");
    entry.tags = string_array_member(item, "tags");
    entry.aliases = string_array_member(item, "aliases");
    entry.mutating = bool_member(item, "mutating");
    entry.high_risk = bool_member(item, "high_risk");
    out.push_back(entry);
  }
  return true;
}

std::vector<std::string> catalog_categories(const std::vector<CatalogEntry>& tools) {
  std::vector<std::string> categories;
  for (const CatalogEntry& entry : tools) {
    if (entry.category.empty()) continue;
    if (std::find(categories.begin(), categories.end(), entry.category) == categories.end()) {
      categories.push_back(entry.category);
    }
  }
  std::sort(categories.begin(), categories.end());
  return categories;
}

std::vector<CatalogEntry> filter_catalog_entries(const std::vector<CatalogEntry>& tools,
                                                 const CatalogQuery& query) {
  std::vector<std::string> tags;
  for (const std::string& tag : query.tags) {
    if (!tag.empty()) tags.push_back(tag);
  }
  const std::string text = lower(query.text);
  std::vector<CatalogEntry> filtered;
  for (const CatalogEntry& entry : tools) {
    if (!query.category.empty() && entry.category != query.category) continue;
    bool tags_match = true;
    for (const std::string& tag : tags) {
      if (std::find(entry.tags.begin(), entry.tags.end(), tag) == entry.tags.end()) {
        tags_match = false;
        break;
      }
    }
    if (!tags_match) continue;
    if (!text.empty()) {
      std::string haystack = entry.name + " " + entry.description + " " + entry.category;
      for (const std::string& alias : entry.aliases) haystack += " " + alias;
      if (lower(haystack).find(text) == std::string::npos) continue;
    }
    filtered.push_back(entry);
  }
  if (query.limit > 0 && filtered.size() > static_cast<std::size_t>(query.limit)) {
    filtered.resize(static_cast<std::size_t>(query.limit));
  }
  return filtered;
}

JsonValue catalog_entry_json(const CatalogEntry& entry) {
  JsonValue value = JsonValue::object();
  value.set("name", JsonValue::string(entry.name));
  value.set("description", JsonValue::string(entry.description));
  value.set("category", JsonValue::string(entry.category));
  JsonValue tags = JsonValue::array();
  for (const std::string& tag : entry.tags) tags.push(JsonValue::string(tag));
  value.set("tags", std::move(tags));
  JsonValue aliases = JsonValue::array();
  for (const std::string& alias : entry.aliases) aliases.push(JsonValue::string(alias));
  value.set("aliases", std::move(aliases));
  value.set("mutating", JsonValue::boolean(entry.mutating));
  value.set("high_risk", JsonValue::boolean(entry.high_risk));
  return value;
}

std::string catalog_path(const std::string& cli_home) {
  return gda::cli::platform::path_join(cli_home, "catalog.json");
}

bool has_offline_catalog(const std::string& cli_home) {
  return gda::cli::platform::fs_exists(catalog_path(cli_home));
}

bool read_offline_catalog(const std::string& cli_home, CatalogDocument& out, std::string& error) {
  error.clear();
  out = CatalogDocument();
  const std::string file = catalog_path(cli_home);
  std::string text;
  if (!gda::cli::platform::fs_read_file(file, text, error)) {
    error = "no offline catalog at " + file + " (run 'gda tool list' against a live instance first).";
    return false;
  }
  JsonValue document;
  std::string parse_error;
  if (!gda::cli::model::parse_json(text, document, parse_error) || !document.is_object()) {
    error = "cannot parse the offline catalog at " + file + ".";
    return false;
  }
  const JsonValue* schema = member(document, "schema_version");
  const JsonValue* hash = member(document, "hash");
  const JsonValue* tools = member(document, "tools");
  if (schema == nullptr || !schema->is_number() || static_cast<int>(schema->as_number()) != kCatalogSchemaVersion ||
      hash == nullptr || !hash->is_string() || tools == nullptr || !tools->is_array()) {
    error = "unsupported offline catalog schema at " + file + ".";
    return false;
  }
  parse_catalog_entries(*tools, out.tools);
  out.schema_version = kCatalogSchemaVersion;
  out.hash = hash->as_string();
  if (hex8(fnv1a32(canonical_catalog(out.tools))) != out.hash) {
    error = "offline catalog hash mismatch at " + file + "; the file was modified or truncated.";
    return false;
  }
  return true;
}

bool write_offline_catalog(const std::string& cli_home, const std::vector<CatalogEntry>& tools,
                           CatalogDocument& out, std::string& error) {
  error.clear();
  out = CatalogDocument();
  out.schema_version = kCatalogSchemaVersion;
  out.tools = tools;
  out.hash = hex8(fnv1a32(canonical_catalog(tools)));
  const std::string file = catalog_path(cli_home);
  if (!gda::cli::platform::fs_make_directories(cli_home, error)) return false;
  JsonValue document = JsonValue::object();
  document.set("schema_version", JsonValue::number(out.schema_version));
  document.set("hash", JsonValue::string(out.hash));
  JsonValue array = JsonValue::array();
  for (const CatalogEntry& entry : tools) array.push(catalog_entry_json(entry));
  document.set("tools", std::move(array));
  std::string text = document.dump_pretty();
  text.push_back('\n');
  const std::string temp = file + "." + std::to_string(gda::cli::platform::process_current_pid()) + ".tmp";
  if (!gda::cli::platform::fs_write_file(temp, text, error)) return false;
  return gda::cli::platform::fs_replace_file(temp, file, error);
}

}  // namespace app
}  // namespace cli
}  // namespace gda
