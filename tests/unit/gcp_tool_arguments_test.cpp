#include "core/control/gcp_tool_arguments.hpp"
#include "tools/base/tool_registry.hpp"
#include "tools/base/tool_spec.hpp"

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <vector>

namespace {

using godot_autopilot::util::JsonValue;

enum class ExpectedKind { string, integer, number, boolean, object, array };

bool KindMatches(const JsonValue &value, ExpectedKind expected) {
  switch (expected) {
  case ExpectedKind::string:
    return value.IsString();
  case ExpectedKind::integer:
    return value.IsInt();
  case ExpectedKind::number:
    return value.IsNumber();
  case ExpectedKind::boolean:
    return value.IsBool();
  case ExpectedKind::object:
    return value.IsObject();
  case ExpectedKind::array:
    return value.IsArray();
  }
  return false;
}

struct TypeCase {
  const char *key;
  const char *type;
  const char *raw;
  ExpectedKind expected;
};

TEST(GcpToolArgumentsTest, RestoresSixDeclaredTypes) {
  const std::vector<TypeCase> cases = {
      {"text", "string", "plain", ExpectedKind::string},
      {"count", "integer", "4", ExpectedKind::integer},
      {"scale", "number", "1.5", ExpectedKind::number},
      {"enabled", "boolean", "true", ExpectedKind::boolean},
      {"payload", "object", R"({"a":1})", ExpectedKind::object},
      {"items", "array", "[1,2]", ExpectedKind::array},
  };
  gda::gcp::Params params;
  std::map<std::string, std::string> types;
  for (const TypeCase &item : cases) {
    params.push_back({item.key, item.raw});
    types[item.key] = item.type;
  }

  const godot_autopilot::control::GcpArgumentBuildResult built =
      godot_autopilot::control::build_gcp_tool_arguments(params, types);
  ASSERT_TRUE(built.ok) << built.error;
  for (const TypeCase &item : cases) {
    const JsonValue *value = built.arguments.Find(item.key);
    ASSERT_NE(value, nullptr) << item.key;
    EXPECT_TRUE(KindMatches(*value, item.expected))
        << item.key << " declared as " << item.type << " got " << value->Dump();
  }
  const JsonValue *count = built.arguments.Find("count");
  ASSERT_NE(count, nullptr);
  EXPECT_EQ(count->GetInt(), 4);
  const JsonValue *scale = built.arguments.Find("scale");
  ASSERT_NE(scale, nullptr);
  EXPECT_DOUBLE_EQ(scale->IsInt() ? static_cast<double>(scale->GetInt())
                                  : scale->GetDouble(),
                   1.5);
  const JsonValue *enabled = built.arguments.Find("enabled");
  ASSERT_NE(enabled, nullptr);
  EXPECT_TRUE(enabled->GetBool());
}

class RegistryToolDirectory final : public gda::control::ToolDirectory {
public:
  explicit RegistryToolDirectory(const godot_autopilot::ToolRegistry &registry)
      : registry_(registry) {}

  std::vector<gda::control::ToolDescription> descriptions() const override {
    std::vector<gda::control::ToolDescription> descriptions;
    for (const std::shared_ptr<godot_autopilot::ToolBase> &tool :
         registry_.all_any()) {
      gda::control::ToolDescription description;
      description.name = tool->meta().name;
      const auto *spec_tool =
          dynamic_cast<const godot_autopilot::SpecTool *>(tool.get());
      if (spec_tool != nullptr) {
        for (const godot_autopilot::ParamSpec &param : spec_tool->spec().params) {
          description.param_types[param.name] = param.type;
        }
      }
      descriptions.push_back(std::move(description));
    }
    return descriptions;
  }

  std::vector<gda::control::CatalogEntry> catalog_entries() const override {
    return {};
  }

private:
  const godot_autopilot::ToolRegistry &registry_;
};

TEST(GcpToolArgumentsTest, IntegralNumberLiteralKeepsIsIntForHandlers) {
  const gda::gcp::Params params = {{"shape", "3"}};
  const std::map<std::string, std::string> types = {{"shape", "number"}};
  const godot_autopilot::control::GcpArgumentBuildResult built =
      godot_autopilot::control::build_gcp_tool_arguments(params, types);
  ASSERT_TRUE(built.ok) << built.error;
  const JsonValue *shape = built.arguments.Find("shape");
  ASSERT_NE(shape, nullptr);
  EXPECT_TRUE(shape->IsInt());
  EXPECT_TRUE(shape->IsNumber());
  EXPECT_EQ(shape->GetInt(), 3);
}

TEST(GcpToolArgumentsTest, IntegerReachesDeclaredHandlerAsNativeInt) {
  godot_autopilot::ToolSpec spec;
  spec.name = "demo_scene_tree";
  spec.params = {{"max_depth", "integer", "", false}};
  JsonValue seen(JsonValue::object_tag);
  spec.handler = [&seen](const JsonValue &args) {
    seen = args;
    JsonValue result(JsonValue::object_tag);
    result["result"] = JsonValue("ok");
    return result;
  };
  godot_autopilot::ToolRegistry registry;
  registry.add(godot_autopilot::make_spec_tool(std::move(spec)));

  const RegistryToolDirectory directory(registry);
  const std::map<std::string, std::string> types =
      godot_autopilot::control::gcp_declared_param_types(
          &directory, "demo_scene_tree");
  ASSERT_EQ(types.size(), 1U);
  ASSERT_EQ(types.at("max_depth"), "integer");

  const gda::gcp::Params params = {{"tool", "demo_scene_tree"},
                                   {"max_depth", "2"}};
  const godot_autopilot::control::GcpArgumentBuildResult built =
      godot_autopilot::control::build_gcp_tool_arguments(params, types);
  ASSERT_TRUE(built.ok) << built.error;
  EXPECT_FALSE(built.arguments.Contains("tool"));

  const std::shared_ptr<godot_autopilot::ToolBase> target =
      registry.find_any("demo_scene_tree");
  ASSERT_NE(target, nullptr);
  const auto *spec_tool =
      dynamic_cast<const godot_autopilot::SpecTool *>(target.get());
  ASSERT_NE(spec_tool, nullptr);
  spec_tool->spec().handler(built.arguments);

  const JsonValue *depth = seen.Find("max_depth");
  ASSERT_NE(depth, nullptr);
  EXPECT_TRUE(depth->IsInt());
  EXPECT_EQ(depth->GetInt(), 2);
}

TEST(GcpToolArgumentsTest, ControlKeysFilteredAndSensitiveParamsPassedThrough) {
  const gda::gcp::Params params = {
      {"tool", "demo"},          {"generation", "3"},
      {"wait", "true"},          {"deferred", "false"},
      {"await_async", "true"},   {"_meta", R"({"gda_token":"x"})"},
      {"api_token", "secret"},   {"password", "secret"},
      {"confirm", "yes"},        {"extra", "raw"},
      {"value", R"({"x":1})"},
  };
  std::map<std::string, std::string> types;
  const godot_autopilot::control::GcpArgumentBuildResult built =
      godot_autopilot::control::build_gcp_tool_arguments(params, types);
  ASSERT_TRUE(built.ok) << built.error;
  const char *const filtered[] = {"tool",      "generation", "wait",
                                   "deferred",  "await_async", "_meta"};
  for (const char *key : filtered) {
    EXPECT_FALSE(built.arguments.Contains(key)) << key;
  }
  for (const char *key : {"api_token", "password"}) {
    EXPECT_TRUE(built.arguments.Contains(key)) << key;
  }
  const JsonValue *confirm = built.arguments.Find("confirm");
  ASSERT_NE(confirm, nullptr);
  EXPECT_TRUE(confirm->IsBool());
  EXPECT_TRUE(confirm->GetBool());
  const JsonValue *extra = built.arguments.Find("extra");
  ASSERT_NE(extra, nullptr);
  EXPECT_TRUE(extra->IsString());
  EXPECT_EQ(extra->GetString(), "raw");
  const JsonValue *value = built.arguments.Find("value");
  ASSERT_NE(value, nullptr);
  EXPECT_TRUE(value->IsString());
}

struct InvalidCase {
  const char *type;
  const char *raw;
};

TEST(GcpToolArgumentsTest, ParseFailureReturnsStructuredInvalidArgument) {
  const std::vector<InvalidCase> cases = {
      {"integer", "abc"},  {"integer", "4.5"},
      {"number", "1x"},    {"number", "nan"},
      {"boolean", "yes"},  {"object", "[1]"},
      {"object", "{bad}"}, {"array", "{}"},
      {"array", "[1,]"},
  };
  for (const InvalidCase &item : cases) {
    const gda::gcp::Params params = {{"param_x", item.raw}};
    const std::map<std::string, std::string> types = {{"param_x", item.type}};
    const godot_autopilot::control::GcpArgumentBuildResult built =
        godot_autopilot::control::build_gcp_tool_arguments(params, types);
    ASSERT_FALSE(built.ok) << item.type << "/" << item.raw;
    EXPECT_TRUE(built.arguments.Empty());
    const JsonValue body = JsonValue::Parse(built.error);
    ASSERT_TRUE(body.IsObject());
    const JsonValue *code = body.Find("code");
    ASSERT_NE(code, nullptr);
    EXPECT_EQ(code->GetString(), "invalid_argument");
    const JsonValue *parameter = body.Find("parameter");
    ASSERT_NE(parameter, nullptr);
    EXPECT_EQ(parameter->GetString(), "param_x");
    const JsonValue *expected = body.Find("expected_type");
    ASSERT_NE(expected, nullptr);
    EXPECT_EQ(expected->GetString(), item.type);
    const JsonValue *error = body.Find("error");
    ASSERT_NE(error, nullptr);
    EXPECT_FALSE(error->GetString().empty());
  }
}

} // namespace
