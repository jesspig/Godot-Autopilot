#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "model/json_value.hpp"

namespace gda {
namespace cli {
namespace services {
namespace store {

struct CacheManifest {
  std::string artifact;
  std::string version;
  std::string source;
  std::string asset;
  std::string sha256;
  std::string platform;
  std::string lang;
  std::string fetched_at;
  double size = 0.0;
  bool builtin = false;
};

struct CacheCleanResult {
  int removed = 0;
  double bytes = 0.0;
  std::string error;
};

std::string cache_root(const std::string& plugin_root);
std::string cache_manifest_dir(const std::string& plugin_root);
std::string cache_manifest_path(const std::string& plugin_root, const CacheManifest& manifest);
std::vector<CacheManifest> list_cache_manifests(const std::string& plugin_root);
bool write_cache_manifest(const std::string& plugin_root, const CacheManifest& manifest, std::string& error);
CacheCleanResult clean_cache(const std::string& plugin_root);

}  // namespace store
}  // namespace services
}  // namespace cli
}  // namespace gda
