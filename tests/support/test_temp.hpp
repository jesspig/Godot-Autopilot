#ifndef GDA_TEST_SUPPORT_TEST_TEMP_HPP
#define GDA_TEST_SUPPORT_TEST_TEMP_HPP

#include <filesystem>
#include <string>

namespace gda_test {

inline std::filesystem::path test_temp_root() {
  const std::filesystem::path root =
      std::filesystem::current_path() / "gda_test_tmp";
  std::error_code ec;
  std::filesystem::create_directories(root, ec);
  return root;
}

inline std::filesystem::path short_temp_root() {
  std::error_code ec;
  const std::filesystem::path preferred("/tmp/gda_test_tmp");
  std::filesystem::create_directories(preferred, ec);
  if (!ec) {
    return preferred;
  }
  ec.clear();
  const std::filesystem::path fallback =
      std::filesystem::temp_directory_path(ec) / "gda_test_tmp";
  std::filesystem::create_directories(fallback, ec);
  return fallback;
}

} // namespace gda_test

#endif