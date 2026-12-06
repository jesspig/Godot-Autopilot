#include <gtest/gtest.h>

#include <string>

#include <version.hpp>

#include "model/version_output.hpp"

TEST(VersionContract, EnvelopeMatchesFrozenShape) {
  const std::string line = gda::cli::model::version_envelope_line(GDA_VERSION);
  const std::string expected = std::string("{\"schema_version\":1,\"ok\":true,\"command\":\"--version\",\"data\":{\"version\":\"") +
                               GDA_VERSION +
                               "\"},\"error\":null,\"meta\":{\"request_id\":\"\",\"instance_id\":\"\",\"project\":\"\",\"duration_ms\":0},\"warnings\":[]}\n";
  EXPECT_EQ(line, expected);
}

TEST(VersionContract, LineEndingIsSingleLf) {
  const std::string line = gda::cli::model::version_envelope_line(GDA_VERSION);
  EXPECT_EQ(line.find('\r'), std::string::npos);
  ASSERT_FALSE(line.empty());
  EXPECT_EQ(line.back(), '\n');
  EXPECT_EQ(line.find("\n\n"), std::string::npos);
  EXPECT_EQ(line.rfind('\n'), line.size() - 1);
}
