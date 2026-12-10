#ifndef GDA_TEST_SUPPORT_TOOL_CATALOG_BASELINE_HPP
#define GDA_TEST_SUPPORT_TOOL_CATALOG_BASELINE_HPP

#include <cstddef>
#include <string>
#include <vector>

namespace gda_test {

struct ToolCatalogRecord {
  std::string name;
  std::string category;
  std::string domain;
  std::string side_effect;
  std::vector<std::string> flags;
  int param_count = -1;
  bool has_action_schema = false;
};

struct ToolCatalogBaseline {
  int schema_version = 0;
  std::size_t expected_catalog_total = 0;
  std::size_t expected_non_empty = 0;
  std::size_t expected_empty = 0;
  std::size_t expected_alias_count = 0;
  std::vector<ToolCatalogRecord> tools;
};

constexpr int kToolCatalogBaselineSchema = 1;

const ToolCatalogBaseline &load_tool_catalog_baseline();
bool validate_tool_catalog_baseline(const ToolCatalogBaseline &baseline, std::string &error);
bool is_high_risk_side_effect(const std::string &side_effect);
bool matches_tool_record(const ToolCatalogRecord &record, const std::string &name,
                         const std::string &category, bool mutating,
                         bool has_schema_params, int param_count);

} // namespace gda_test

#endif
