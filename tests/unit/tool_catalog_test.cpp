#include "core/command_queue.hpp"
#include "tools/base/dispatch.hpp"
#include "tools/base/register_all.hpp"
#include "tools/base/tool_surface.hpp"
#include "tools/base/tool_catalog.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <thread>
#include <vector>

using godot_autopilot::ToolCatalog;
using godot_autopilot::ToolInfo;

namespace {

ToolInfo make_tool(const std::string &name, const std::string &category) {
  ToolInfo info;
  info.name = name;
  info.description = "desc of " + name;
  info.category = category;
  info.tags = {"tag_a", "tag_b"};
  info.input_schema = godot_autopilot::util::JsonValue(godot_autopilot::util::JsonValue::object_tag);
  return info;
}

} // namespace

TEST(ToolCatalogTest, AddAndGetTool) {
  ToolCatalog catalog;
  catalog.add_tool(make_tool("alpha", "CatA"));
  auto info = catalog.get_tool("alpha");
  ASSERT_TRUE(info.has_value());
  EXPECT_EQ(info->description, "desc of alpha");
  EXPECT_EQ(info->category, "CatA");
  EXPECT_EQ(info->tags.size(), 2u);
}

TEST(ToolCatalogTest, GetMissingToolReturnsNullptr) {
  ToolCatalog catalog;
  EXPECT_FALSE(catalog.get_tool("nope").has_value());
}

TEST(ToolCatalogTest, DuplicateAddOverwrites) {
  ToolCatalog catalog;
  ToolInfo first = make_tool("dup", "CatA");
  first.description = "first";
  catalog.add_tool(first);
  ToolInfo second = make_tool("dup", "CatB");
  second.description = "second";
  catalog.add_tool(second);
  EXPECT_EQ(catalog.size(), 1u);
  auto info = catalog.get_tool("dup");
  ASSERT_TRUE(info.has_value());
  EXPECT_EQ(info->description, "second");
  EXPECT_EQ(info->category, "CatB");
}

TEST(ToolCatalogTest, GetAllToolsReturnsAll) {
  ToolCatalog catalog;
  catalog.add_tool(make_tool("one", "CatA"));
  catalog.add_tool(make_tool("two", "CatB"));
  catalog.add_tool(make_tool("three", "CatC"));
  auto all = catalog.get_all_tools();
  ASSERT_EQ(all.size(), 3u);
  std::vector<std::string> names;
  for (const auto &info : all) {
    names.push_back(info.name);
  }
  EXPECT_NE(std::find(names.begin(), names.end(), "one"), names.end());
  EXPECT_NE(std::find(names.begin(), names.end(), "two"), names.end());
  EXPECT_NE(std::find(names.begin(), names.end(), "three"), names.end());
}

TEST(ToolCatalogTest, CategoriesAreUnique) {
  ToolCatalog catalog;
  catalog.add_tool(make_tool("a", "Same"));
  catalog.add_tool(make_tool("b", "Same"));
  catalog.add_tool(make_tool("c", "Other"));
  auto categories = catalog.get_categories();
  ASSERT_EQ(categories.size(), 2u);
  EXPECT_NE(std::find(categories.begin(), categories.end(), "Same"),
            categories.end());
  EXPECT_NE(std::find(categories.begin(), categories.end(), "Other"),
            categories.end());
}

TEST(ToolCatalogTest, ConcurrentAddIsSafe) {
  ToolCatalog catalog;
  const int kThreads = 8;
  const int kPerThread = 25;
  std::vector<std::thread> threads;
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&catalog, t] {
      for (int i = 0; i < kPerThread; ++i) {
        catalog.add_tool(make_tool(
            "ct_" + std::to_string(t) + "_" + std::to_string(i), "Cat"));
      }
    });
  }
  for (auto &th : threads) {
    th.join();
  }
  EXPECT_EQ(catalog.size(), static_cast<size_t>(kThreads * kPerThread));
  EXPECT_EQ(catalog.get_all_tools().size(),
            static_cast<size_t>(kThreads * kPerThread));
  EXPECT_TRUE(catalog.get_tool("ct_0_0").has_value());
  EXPECT_TRUE(catalog.get_tool("ct_7_24").has_value());
}

TEST(ToolCatalogTest, SurfaceEntryMatchesCatalogFixtureProjection) {
  godot_autopilot::CommandQueue queue;
  godot_autopilot::install_tool_handlers(queue, 9599);
  const auto surface = godot_autopilot::acquire_tool_surface();
  ASSERT_NE(surface, nullptr);
  const auto info = surface->catalog->get_tool("search_tools");
  ASSERT_TRUE(info.has_value());
  const auto gcp = std::find_if(
      surface->gcp_catalog->begin(), surface->gcp_catalog->end(),
      [](const gda::control::CatalogEntry &entry) {
        return entry.name == "search_tools";
      });
  ASSERT_NE(gcp, surface->gcp_catalog->end());
  EXPECT_EQ(gcp->name, info->name);
  EXPECT_EQ(gcp->description, info->description);
  EXPECT_EQ(gcp->category, info->category);
  EXPECT_EQ(gcp->tags, info->tags);
  godot_autopilot::util::JsonValue serialized(
      godot_autopilot::util::JsonValue::object_tag);
  serialized["name"] = godot_autopilot::util::JsonValue(gcp->name);
  serialized["description"] =
      godot_autopilot::util::JsonValue(gcp->description);
  serialized["category"] = godot_autopilot::util::JsonValue(gcp->category);
  godot_autopilot::util::JsonValue tags(godot_autopilot::util::JsonValue::array_tag);
  for (const auto &tag : gcp->tags) {
    tags.PushBack(godot_autopilot::util::JsonValue(tag));
  }
  serialized["tags"] = std::move(tags);
  godot_autopilot::util::JsonValue aliases(
      godot_autopilot::util::JsonValue::array_tag);
  for (const auto &alias : gcp->aliases) {
    aliases.PushBack(godot_autopilot::util::JsonValue(alias));
  }
  serialized["aliases"] = std::move(aliases);
  serialized["mutating"] =
      godot_autopilot::util::JsonValue(gcp->mutating);
  serialized["high_risk"] =
      godot_autopilot::util::JsonValue(gcp->high_risk);
  EXPECT_EQ(serialized.GetObject().size(), 7u);
  godot_autopilot::dispatch::clear_handlers();
  godot_autopilot::clear_active_registry();
}