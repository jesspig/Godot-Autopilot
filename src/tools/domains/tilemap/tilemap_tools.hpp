#ifndef GODOT_AUTOPILOT_TILEMAP_TOOLS_HPP
#define GODOT_AUTOPILOT_TILEMAP_TOOLS_HPP

#include "util/json_value.hpp"
#include <memory>
#include <string>
#include <vector>

#include "tools/domains/tilemap/tilemap_ops.hpp"
#include <tools/base/tool_spec.hpp>
#include <tools/base/tool_lifecycle.hpp>

namespace godot_autopilot {
namespace tilemap_tools {

namespace {

const std::vector<ParamSpec> kCreateTilemapParams = {
    {"name", "string", "TileMap node name (default: TileMap)", false},
    {"tile_size", "integer", "Tile size in pixels, sets the default TileSet tile_size (default: 16)", false},
    {"format", "integer", "Cell quadrant size in pixels (default: 16)", false},
    {"parent_path", "string", "Parent node path; omit to add at the scene root (errors when the scene has no root)", false},
};

const std::vector<ParamSpec> kSetTilemapCellsParams = {
    {"node_path", "string", "Path to the TileMap or TileMapLayer node", true},
    {"cells", "array", "Array of cells, each {\"x\":int,\"y\":int,\"source_id\":int,\"atlas_coords\":{\"x\":int,\"y\":int}} — source_id is required per entry. An entry with source_id -1 clears the cell. Use either cells or the from/to rect form", false},
    {"from", "object", "Inclusive first corner cell {x, y} for the rect form; corners are normalized internally", false},
    {"to", "object", "Inclusive opposite corner cell {x, y} for the rect form", false},
    {"source_id", "integer", "TileSet source ID for the rect form; required and >= 0 unless erase is true", false},
    {"atlas_coords", "object", "Atlas coords {x, y} for the rect form; required unless erase is true", false},
    {"alternative", "integer", "Alternative tile id for the rect form (default: 0)", false},
    {"erase", "boolean", "Clear every cell in the rect instead of placing tiles (default: false)", false},
    {"layer", "integer", "Tile layer index (default: 0); TileMapLayer nodes ignore it", false},
};

const std::vector<ParamSpec> kCreateTilemapTilesetParams = {
    {"name", "string", "Resource name used as the memory:// reference for later tools (default: TileSet)", false},
    {"tile_size", "integer", "Base tile size in pixels (default: 16)", false},
};

inline godot_autopilot::util::JsonValue tilemap_cell_args(const godot_autopilot::util::JsonValue &args) {
  godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
  const godot_autopilot::util::JsonValue *path = args.Find("path");
  if (path != nullptr) {
    out["node_path"] = *path;
  }
  const godot_autopilot::util::JsonValue *layer = args.Find("layer");
  if (layer != nullptr) {
    out["layer"] = *layer;
  }
  godot_autopilot::util::JsonValue cell(godot_autopilot::util::JsonValue::object_tag);
  const godot_autopilot::util::JsonValue *x = args.Find("x");
  const godot_autopilot::util::JsonValue *y = args.Find("y");
  if (x != nullptr) cell["x"] = *x;
  if (y != nullptr) cell["y"] = *y;
  const godot_autopilot::util::JsonValue *source_id = args.Find("source_id");
  cell["source_id"] =
      source_id != nullptr ? *source_id : godot_autopilot::util::JsonValue(static_cast<int64_t>(0));
  const godot_autopilot::util::JsonValue *atlas = args.Find("atlas_coords");
  if (atlas != nullptr) {
    cell["atlas_coords"] = *atlas;
  } else {
    godot_autopilot::util::JsonValue default_atlas(godot_autopilot::util::JsonValue::object_tag);
    default_atlas["x"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(-1));
    default_atlas["y"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(-1));
    cell["atlas_coords"] = std::move(default_atlas);
  }
  godot_autopilot::util::JsonValue cells(godot_autopilot::util::JsonValue::array_tag);
  cells.PushBack(std::move(cell));
  out["cells"] = std::move(cells);
  return out;
}

inline godot_autopilot::util::JsonValue validate_tilemap_cell_args(const godot_autopilot::util::JsonValue &args) {
  const godot_autopilot::util::JsonValue *path = args.Find("path");
  const godot_autopilot::util::JsonValue *x = args.Find("x");
  const godot_autopilot::util::JsonValue *y = args.Find("y");
  if (path == nullptr || !path->IsString()) {
    godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
    error["error"] = godot_autopilot::util::JsonValue("missing required parameter: path");
    return error;
  }
  if (x == nullptr || !x->IsInt()) {
    godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
    error["error"] = godot_autopilot::util::JsonValue("missing required parameter: x");
    return error;
  }
  if (y == nullptr || !y->IsInt()) {
    godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
    error["error"] = godot_autopilot::util::JsonValue("missing required parameter: y");
    return error;
  }
  return godot_autopilot::util::JsonValue();
}

inline godot_autopilot::util::JsonValue project_tilemap_cell_result(const godot_autopilot::util::JsonValue &) {
  godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
  out["result"] = godot_autopilot::util::JsonValue("ok");
  return out;
}

} // namespace

inline std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> make_tools() {
  std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> v;
  v.reserve(5);
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_tilemap")
      .desc("Create a TileMap node in the edited scene and attach a default TileSet with the given tile size. Optional name (default TileMap), tile_size in pixels (default 16), format (cell quadrant size, default 16) and parent_path (omit to add at the scene root). Returns class, name, path and object_id.")
      .category("TileMap")
      .tags({"tilemap", "create"})
      .side_effect(SideEffect::WritesScene)
      .flags(tool_flags::kNone | tool_flags::kSceneTarget)
      .params(kCreateTilemapParams)
      .handler(tilemap_ops::handle_create)
      .build()));
  v.push_back(make_spec_tool(with_aliases(ToolSpec::builder()
      .name("set_tilemap_cells")
      .desc("Set cells on a TileMap or TileMapLayer node in one call, in three forms. Single or batch: pass 'cells', an array of explicit cells. Rect: pass 'from' and 'to' inclusive corner cells (order does not matter) plus source_id/atlas_coords/alternative, or erase=true to clear the rect; the rect is capped at 100000 cells per call, so split bigger areas into chunks. Single cell: a cells array with one entry. An entry or rect with source_id -1 / erase clears cells. Invalid cell entries are skipped and reported via error plus warnings. Keep batches reasonably sized; generate big layouts programmatically with execute_script or code_execute. Returns set_count and layer for the cells form, or the rect metadata (set_count, from, to, width, height, undo) for the from/to form. Example: {\"node_path\": \"TileMap\", \"cells\": [{\"x\": 0, \"y\": 0, \"source_id\": 0, \"atlas_coords\": {\"x\": 0, \"y\": 0}}]} or {\"node_path\": \"TileMap\", \"from\": {\"x\": 0, \"y\": 0}, \"to\": {\"x\": 9, \"y\": 9}, \"source_id\": 0, \"atlas_coords\": {\"x\": 0, \"y\": 0}}.")
      .category("TileMap")
      .tags({"tilemap", "cell", "set", "batch", "fill", "rect", "single"})
      .side_effect(SideEffect::WritesScene)
      .flags(tool_flags::kNone | tool_flags::kSceneTarget)
      .params(kSetTilemapCellsParams)
      .handler(tilemap_ops::handle_set_cells)
      .raw_schema({})
      .aliases({})
      .examples({"{\"node_path\": \"TileMap\", \"cells\": [{\"x\": 0, \"y\": 0, \"source_id\": 0}]}",
       "{\"node_path\": \"TileMap\", \"from\": {\"x\": 0, \"y\": 0}, \"to\": {\"x\": 9, \"y\": 9}, \"source_id\": 0, \"atlas_coords\": {\"x\": 0, \"y\": 0}}"})
      .build(),
      {
          ToolAlias{
              "set_tilemap_cell", "set_tilemap_cells",
              tilemap_cell_args, project_tilemap_cell_result, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion,
              validate_tilemap_cell_args},
          ToolAlias{
              "fill_tilemap_rect", "set_tilemap_cells",
              {}, {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion,
              [](const godot_autopilot::util::JsonValue &args) {
                const godot_autopilot::util::JsonValue *path = args.Find("node_path");
                const godot_autopilot::util::JsonValue *from = args.Find("from");
                const godot_autopilot::util::JsonValue *to = args.Find("to");
                if (path == nullptr || !path->IsString()) {
                  godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
                  error["error"] = godot_autopilot::util::JsonValue(
                      "missing required parameter: node_path");
                  return error;
                }
                if (from == nullptr || !from->IsObject()) {
                  godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
                  error["error"] =
                      godot_autopilot::util::JsonValue("missing required parameter: from");
                  return error;
                }
                if (to == nullptr || !to->IsObject()) {
                  godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
                  error["error"] =
                      godot_autopilot::util::JsonValue("missing required parameter: to");
                  return error;
                }
                return godot_autopilot::util::JsonValue();
              }},
      })));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_tilemap_tileset")
      .desc("Create a TileSet resource in memory and register it as memory://<name>; nothing is written to disk. Optional name (default TileSet) and tile_size in pixels (default 16). update_tileset (actions add_atlas_source, add_physics_layer, set_tile_collision) references it by name. Returns class, name, path and object_id.")
      .category("TileMap")
      .tags({"tileset", "create"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kCreateTilemapTilesetParams)
      .handler(tilemap_ops::handle_tileset_create)
      .build()));
  return v;
}

} // namespace tilemap_tools
} // namespace godot_autopilot

#endif