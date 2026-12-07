#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gda {
namespace cli {
namespace services {
namespace docs {

struct DocsMetaEngine {
  int major = 0;
  int minor = 0;
  int patch = 0;
  std::string status = "stable";
  std::string full_name;
};

struct DocsMeta {
  int schema = 1;
  std::string key;
  DocsMetaEngine engine;
  std::string source_binary;
  std::string synced_at;
  double bytes = 0.0;
  std::string sha256;
};

struct DocsBucket {
  std::string key;
  std::string dir;
  std::string api_path;
  std::string meta_path;
  std::string text;
  DocsMeta meta;
};

struct DocsBucketSummary {
  std::string key;
  std::string dir;
  DocsMeta meta;
};

std::string docs_root(const std::string& plugin_root);
bool valid_bucket_key(std::string_view key);
std::string bucket_key(int major, int minor, std::string_view status);
std::string bucket_dir(const std::string& plugin_root, std::string_view key);
bool read_docs_meta(const std::string& plugin_root, std::string_view key, DocsMeta& out);
bool read_docs_bucket(const std::string& plugin_root, std::string_view key, DocsBucket& out);
bool write_docs_bucket(const std::string& plugin_root, std::string_view key, std::string_view text,
                       const DocsMeta& meta, DocsMeta& out, std::string& error);
std::vector<DocsBucketSummary> list_docs_buckets(const std::string& plugin_root);
std::vector<std::string> clear_docs_buckets(const std::string& plugin_root,
                                            const std::vector<std::string>& keys);

}  // namespace docs
}  // namespace services
}  // namespace cli
}  // namespace gda
