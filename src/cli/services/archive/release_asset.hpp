#pragma once

#include <string>
#include <string_view>

namespace gda {
namespace cli {
namespace services {
namespace archive {

struct ReleaseAsset {
  std::string path;
  std::string source;
};

bool download_release_asset(std::string_view asset, std::string_view version, const std::string& dest_dir,
                            ReleaseAsset& out, std::string& error);

}  // namespace archive
}  // namespace services
}  // namespace cli
}  // namespace gda
