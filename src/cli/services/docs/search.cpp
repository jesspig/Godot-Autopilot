#include "services/docs/search.hpp"

#include <algorithm>
#include <cstddef>
#include <cctype>
#include <string>
#include <vector>

namespace gda {
namespace cli {
namespace services {
namespace docs {
namespace {

constexpr EntryKind kKindOrder[] = {EntryKind::kClass,     EntryKind::kMethod, EntryKind::kProperty,
                                    EntryKind::kSignal,    EntryKind::kEnum,   EntryKind::kConstant,
                                    EntryKind::kUtility};
constexpr std::size_t kKindCount = sizeof(kKindOrder) / sizeof(kKindOrder[0]);

const char* const kSectionOrder[] = {"methods", "properties", "signals", "enums", "constants", "operators",
                                     "constructors"};
constexpr std::size_t kSectionCount = sizeof(kSectionOrder) / sizeof(kSectionOrder[0]);

std::string lower(std::string_view text) {
  std::string out(text);
  for (char& ch : out) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return out;
}

bool locale_less(const std::string& left, const std::string& right) {
  const std::string low_left = lower(left);
  const std::string low_right = lower(right);
  if (low_left != low_right) return low_left < low_right;
  return left < right;
}

int kind_index(EntryKind kind) {
  for (std::size_t index = 0; index < kKindCount; ++index) {
    if (kKindOrder[index] == kind) return static_cast<int>(index);
  }
  return static_cast<int>(kKindCount);
}

int section_index(const std::string& section) {
  for (std::size_t index = 0; index < kSectionCount; ++index) {
    if (section == kSectionOrder[index]) return static_cast<int>(index);
  }
  return static_cast<int>(kSectionCount);
}

int score_entry(const Entry& entry, const std::string& query) {
  const std::string name = lower(entry.name);
  if (name == query) return 100;
  if (name.rfind(query, 0) == 0) return 80;
  if (name.find(query) != std::string::npos) return 60;
  if (lower(entry.summary).find(query) != std::string::npos) return 30;
  return 0;
}

}  // namespace

bool parse_kind(std::string_view text, EntryKind& out) {
  const std::string value(text);
  for (std::size_t index = 0; index < kKindCount; ++index) {
    if (value == kind_name(kKindOrder[index])) {
      out = kKindOrder[index];
      return true;
    }
  }
  return false;
}

bool parse_section(std::string_view text, std::string& out) {
  const std::string value(text);
  if (value == "all" || value == "brief" || value == "description") {
    out = value;
    return true;
  }
  for (std::size_t index = 0; index < kSectionCount; ++index) {
    if (value == kSectionOrder[index]) {
      out = value;
      return true;
    }
  }
  return false;
}

bool parse_limit(int value, int& out) {
  if (value < 1 || value > 200) return false;
  out = value;
  return true;
}

const ApiClass* get_api_class(const ApiIndex& index, const std::string& name) {
  if (name == "@GlobalScope") return &index.global_scope;
  for (const ApiClass& cls : index.classes) {
    if (cls.name == name) return &cls;
  }
  for (const ApiClass& cls : index.builtins) {
    if (cls.name == name) return &cls;
  }
  const std::string needle = lower(name);
  for (const ApiClass& cls : index.classes) {
    if (lower(cls.name) == needle) return &cls;
  }
  for (const ApiClass& cls : index.builtins) {
    if (lower(cls.name) == needle) return &cls;
  }
  return nullptr;
}

SearchResult search_docs(const ApiIndex& index, const std::string& query, const std::string& class_name,
                        const std::string& kind, int limit) {
  SearchResult result;
  const std::string normalized = lower(query);
  if (normalized.empty()) return result;
  EntryKind kind_filter = EntryKind::kClass;
  const bool has_kind = !kind.empty() && parse_kind(kind, kind_filter);
  const std::string class_needle = lower(class_name);
  for (const Entry& entry : index.entries) {
    if (has_kind && entry.kind != kind_filter) continue;
    if (!class_needle.empty() && lower(entry.class_name) != class_needle) continue;
    const int score = score_entry(entry, normalized);
    if (score <= 0) continue;
    SearchHit hit;
    hit.entry = entry;
    hit.score = score;
    result.results.push_back(hit);
  }
  std::sort(result.results.begin(), result.results.end(), [](const SearchHit& left, const SearchHit& right) {
    if (left.score != right.score) return left.score > right.score;
    const int left_kind = kind_index(left.entry.kind);
    const int right_kind = kind_index(right.entry.kind);
    if (left_kind != right_kind) return left_kind < right_kind;
    if (left.entry.class_name != right.entry.class_name) {
      return locale_less(left.entry.class_name, right.entry.class_name);
    }
    return locale_less(left.entry.name, right.entry.name);
  });
  result.total = static_cast<int>(result.results.size());
  if (limit > 0 && result.results.size() > static_cast<std::size_t>(limit)) {
    result.results.resize(static_cast<std::size_t>(limit));
  }
  return result;
}

std::vector<ClassMember> class_members(const ApiClass& cls) {
  std::vector<ClassMember> members;
  const EntryKind method_kind = cls.name == "@GlobalScope" ? EntryKind::kUtility : EntryKind::kMethod;
  for (const Method& method : cls.methods) {
    ClassMember member;
    member.entry.kind = method_kind;
    member.entry.class_name = cls.name;
    member.entry.name = method.name;
    member.entry.signature = method.signature;
    member.entry.summary = method.description;
    member.section = "methods";
    members.push_back(member);
  }
  for (const Property& property : cls.properties) {
    ClassMember member;
    member.entry.kind = EntryKind::kProperty;
    member.entry.class_name = cls.name;
    member.entry.name = property.name;
    member.entry.signature = property.signature;
    member.entry.summary = property.description;
    member.section = "properties";
    members.push_back(member);
  }
  for (const Signal& signal : cls.signals) {
    ClassMember member;
    member.entry.kind = EntryKind::kSignal;
    member.entry.class_name = cls.name;
    member.entry.name = signal.name;
    member.entry.signature = signal.signature;
    member.entry.summary = signal.description;
    member.section = "signals";
    members.push_back(member);
  }
  for (const Enum& item : cls.enums) {
    ClassMember member;
    member.entry.kind = EntryKind::kEnum;
    member.entry.class_name = cls.name;
    member.entry.name = item.name;
    member.entry.signature = item.signature;
    member.entry.summary = item.summary();
    member.section = "enums";
    members.push_back(member);
    for (const EnumValue& value : item.values) {
      ClassMember entry;
      entry.entry.kind = EntryKind::kConstant;
      entry.entry.class_name = cls.name;
      entry.entry.name = value.name;
      entry.entry.signature = item.name + "." + value.name + " = " + stringify_value(value.value);
      entry.entry.summary = value.description;
      entry.section = "enums";
      members.push_back(entry);
    }
  }
  for (const Constant& constant : cls.constants) {
    ClassMember member;
    member.entry.kind = EntryKind::kConstant;
    member.entry.class_name = cls.name;
    member.entry.name = constant.name;
    member.entry.signature = constant.signature;
    member.entry.summary = constant.description;
    member.section = "constants";
    members.push_back(member);
  }
  for (const Operator& op : cls.operators) {
    ClassMember member;
    member.entry.kind = EntryKind::kMethod;
    member.entry.class_name = cls.name;
    member.entry.name = op.name;
    member.entry.signature = op.signature;
    member.entry.summary = op.description;
    member.section = "operators";
    members.push_back(member);
  }
  for (const Constructor& constructor : cls.constructors) {
    ClassMember member;
    member.entry.kind = EntryKind::kMethod;
    member.entry.class_name = cls.name;
    member.entry.name = constructor.name;
    member.entry.signature = constructor.signature;
    member.entry.summary = constructor.description;
    member.section = "constructors";
    members.push_back(member);
  }
  std::sort(members.begin(), members.end(), [](const ClassMember& left, const ClassMember& right) {
    const int left_section = section_index(left.section);
    const int right_section = section_index(right.section);
    if (left_section != right_section) return left_section < right_section;
    if (left.entry.name != right.entry.name) return locale_less(left.entry.name, right.entry.name);
    return locale_less(left.entry.signature, right.entry.signature);
  });
  return members;
}

std::vector<ClassMember> resolve_member(const ApiIndex& index, const std::string& class_name,
                                        const std::string& name, const std::string& kind, bool& class_found) {
  class_found = false;
  const ApiClass* cls = get_api_class(index, class_name);
  if (cls == nullptr) return {};
  class_found = true;
  EntryKind kind_filter = EntryKind::kClass;
  const bool has_kind = !kind.empty() && parse_kind(kind, kind_filter);
  const std::vector<ClassMember> members = class_members(*cls);
  std::vector<ClassMember> exact;
  std::vector<ClassMember> insensitive;
  const std::string needle = lower(name);
  for (const ClassMember& member : members) {
    if (has_kind && member.entry.kind != kind_filter) continue;
    if (member.entry.name == name) exact.push_back(member);
    else if (lower(member.entry.name) == needle) insensitive.push_back(member);
  }
  return exact.empty() ? insensitive : exact;
}

}  // namespace docs
}  // namespace services
}  // namespace cli
}  // namespace gda
