#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "services/docs/api.hpp"

namespace gda {
namespace cli {
namespace services {
namespace docs {

struct SearchHit {
  Entry entry;
  int score = 0;
};

struct SearchResult {
  std::vector<SearchHit> results;
  int total = 0;
};

struct ClassMember {
  Entry entry;
  std::string section;
};

bool parse_kind(std::string_view text, EntryKind& out);
bool parse_section(std::string_view text, std::string& out);
bool parse_limit(int value, int& out);
const ApiClass* get_api_class(const ApiIndex& index, const std::string& name);
SearchResult search_docs(const ApiIndex& index, const std::string& query, const std::string& class_name,
                        const std::string& kind, int limit);
std::vector<ClassMember> class_members(const ApiClass& cls);
std::vector<ClassMember> resolve_member(const ApiIndex& index, const std::string& class_name,
                                        const std::string& name, const std::string& kind, bool& class_found);

}  // namespace docs
}  // namespace services
}  // namespace cli
}  // namespace gda
