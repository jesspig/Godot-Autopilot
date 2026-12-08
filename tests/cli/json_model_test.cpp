#include <gtest/gtest.h>

#include <string>

#include "model/json_parse.hpp"
#include "model/json_value.hpp"

using gda::cli::model::JsonValue;
using gda::cli::model::parse_json;

TEST(JsonValue, PreservesInsertionOrder) {
  JsonValue value = JsonValue::object();
  value.set("zeta", JsonValue::number(1));
  value.set("alpha", JsonValue::string("x"));
  value.set("mid", JsonValue::boolean(true));
  EXPECT_EQ(value.dump_compact(), "{\"zeta\":1,\"alpha\":\"x\",\"mid\":true}");
}

TEST(JsonValue, ReplacesExistingKeyInPlace) {
  JsonValue value = JsonValue::object();
  value.set("a", JsonValue::number(1));
  value.set("b", JsonValue::number(2));
  value.set("a", JsonValue::number(3));
  EXPECT_EQ(value.dump_compact(), "{\"a\":3,\"b\":2}");
}

TEST(JsonValue, EscapesStringsLikeJsonStringify) {
  JsonValue value = JsonValue::object();
  value.set("quote", JsonValue::string("a\"b"));
  value.set("slash", JsonValue::string("a\\b"));
  value.set("newline", JsonValue::string("a\nb"));
  value.set("tab", JsonValue::string("a\tb"));
  value.set("control", JsonValue::string("a" + std::string(1, '\x01') + "b"));
  value.set("unicode", JsonValue::string("\xe4\xb8\xad"));
  EXPECT_EQ(value.dump_compact(),
            "{\"quote\":\"a\\\"b\",\"slash\":\"a\\\\b\",\"newline\":\"a\\nb\",\"tab\":\"a\\tb\","
            "\"control\":\"a\\u0001b\",\"unicode\":\"\xe4\xb8\xad\"}");
}

TEST(JsonValue, FormatsNumbersLikeEcmaScript) {
  const struct {
    double value;
    const char* expected;
  } cases[] = {
      {0.0, "0"},        {-0.0, "0"},          {1.0, "1"},          {-1.5, "-1.5"},
      {42.0, "42"},      {123.456, "123.456"}, {1e21, "1e+21"},     {1e-7, "1e-7"},
      {1e-6, "0.000001"}, {1e20, "100000000000000000000"},
      {1.2345678901234568e18, "1234567890123456800"},
  };
  for (const auto& entry : cases) {
    JsonValue value = JsonValue::number(entry.value);
    EXPECT_EQ(value.dump_compact(), entry.expected) << entry.value;
  }
}

TEST(JsonValue, PrettyPrintUsesTwoSpaces) {
  JsonValue value = JsonValue::object();
  value.set("a", JsonValue::number(1));
  JsonValue items = JsonValue::array();
  items.push(JsonValue::number(2));
  items.push(JsonValue::string("x"));
  value.set("b", std::move(items));
  value.set("c", JsonValue::object());
  EXPECT_EQ(value.dump_pretty(),
            "{\n  \"a\": 1,\n  \"b\": [\n    2,\n    \"x\"\n  ],\n  \"c\": {}\n}");
}

TEST(JsonValue, PrettyPrintEmptyContainersStayInline) {
  EXPECT_EQ(JsonValue::array().dump_pretty(), "[]");
  EXPECT_EQ(JsonValue::object().dump_pretty(), "{}");
}

TEST(JsonParse, KeepsDocumentOrder) {
  JsonValue value;
  std::string error;
  ASSERT_TRUE(parse_json("{\"z\":1,\"a\":{\"y\":true,\"b\":null},\"m\":[1,\"two\"]}", value, error)) << error;
  EXPECT_EQ(value.dump_compact(), "{\"z\":1,\"a\":{\"y\":true,\"b\":null},\"m\":[1,\"two\"]}");
}

TEST(JsonParse, DecodesEscapesAndUnicode) {
  JsonValue value;
  std::string error;
  ASSERT_TRUE(parse_json("{\"s\":\"a\\u4e2d\\nb\"}", value, error)) << error;
  const JsonValue* text = value.find("s");
  ASSERT_NE(text, nullptr);
  EXPECT_EQ(text->as_string(), "a\xe4\xb8\xad\nb");
}

TEST(JsonParse, RoundTripsNumbers) {
  JsonValue value;
  std::string error;
  ASSERT_TRUE(parse_json("[0,1,-1,1.5,1e21,1e-7]", value, error)) << error;
  EXPECT_EQ(value.dump_compact(), "[0,1,-1,1.5,1e+21,1e-7]");
}

TEST(JsonParse, RejectsInvalidDocument) {
  JsonValue value;
  std::string error;
  EXPECT_FALSE(parse_json("{", value, error));
  EXPECT_FALSE(error.empty());
}
