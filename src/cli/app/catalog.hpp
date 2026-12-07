#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace app {

struct CatalogEntry {
  std::string name;
  std::string description;
  std::string category;
  std::vector<std::string> tags;
  std::vector<std::string> aliases;
  bool mutating = false;
  bool high_risk = false;
};

struct CatalogQuery {
  std::string category;
  std::vector<std::string> tags;
  std::string text;
  int limit = 0;
};

struct CatalogDocument {
  int schema_version = 1;
  std::string hash;
  std::vector<CatalogEntry> tools;
};

bool parse_catalog_entries(const model::JsonValue& value, std::vector<CatalogEntry>& out);
std::vector<std::string> catalog_categories(const std::vector<CatalogEntry>& tools);
std::vector<CatalogEntry> filter_catalog_entries(const std::vector<CatalogEntry>& tools,
                                                 const CatalogQuery& query);
model::JsonValue catalog_entry_json(const CatalogEntry& entry);

std::string catalog_path(const std::string& cli_home);
bool has_offline_catalog(const std::string& cli_home);
bool read_offline_catalog(const std::string& cli_home, CatalogDocument& out, std::string& error);
bool write_offline_catalog(const std::string& cli_home, const std::vector<CatalogEntry>& tools,
                           CatalogDocument& out, std::string& error);

}  // namespace app
}  // namespace cli
}  // namespace gda
