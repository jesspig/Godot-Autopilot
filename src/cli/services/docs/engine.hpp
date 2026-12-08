#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "services/docs/api.hpp"
#include "services/docs/store.hpp"

namespace gda {
namespace cli {
namespace services {
namespace docs {

struct EngineResolution {
  std::string key;
  std::string source;
  std::string binary;
  ApiHeader version;
};

bool read_godot_version(const std::string& binary, ApiHeader& version, std::string& error);
bool read_project_pin(const std::string& project, ApiHeader& out);
bool resolve_engine(std::string_view explicit_godot, const std::string& project, const std::string& plugin_root,
                    EngineResolution& out, std::string& error);
bool export_docs(const std::string& binary, const std::string& project, int timeout_millis, std::string& text,
                 std::string& error);
bool load_docs_index(const std::string& plugin_root, std::string_view key, ApiIndex& out, std::string& error,
                     std::string* raw_text);
bool load_external_docs(const std::string& path, ApiIndex& out, std::string& error);

}  // namespace docs
}  // namespace services
}  // namespace cli
}  // namespace gda
