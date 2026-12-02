#ifndef GODOT_AUTOPILOT_CAPTURE_TOOLS_HPP
#define GODOT_AUTOPILOT_CAPTURE_TOOLS_HPP

#include <tools/base/tool_spec.hpp>
#include <tools/base/tool_lifecycle.hpp>
#include "tools/domains/capture/capture_ops.hpp"

#include <memory>
#include <string>
#include <vector>
#include "util/json_value.hpp"

namespace godot_autopilot {
namespace capture_tools {

namespace {

const std::vector<ParamSpec> kCaptureEditorViewportParams = {
    {"target", "string", "Target to capture: 'editor' (default) grabs the editor 2D viewport with a fallback to the 3D viewport; 'game' captures the running game's root window over the runtime channel — requires a game launched from the editor whose project loads the godot-autopilot extension", false},
    {"timeout_ms", "integer", "Response timeout in milliseconds for target='game' (default: 5000, max: 25000); ignored for target='editor'; when after_frames/when delay a game capture it also bounds the in-game wait and the game answers with a structured error (code when_timeout, plus frames_waited) on expiry. The host waits timeout_ms + 2000 ms and that budget must stay below the 30 s HTTP transport timeout, so 25000 ms is the hard cap — split long waits into shorter calls", false},
    {"save", "boolean", "Applies to both targets: when true a persistent copy of the PNG is written after the image is produced (editor target: directly; game target: after the editor reads it back from the OS-cache transport file), the result gains saved_path (and path for compatibility) and the destination keeps the 20 most recent gda_capture files (default: false)", false},
    {"save_dir", "string", "Directory for the save copy, applies to both targets: a res:// directory inside the project root (created recursively) or an absolute path inside the GDA captures directory; any other user:// or outside-project path is rejected with path rejected. Passing save_dir implies save=true. Default: the GDA captures directory", false},
    {"region", "object", "Applies to both targets: crop the captured image to {x, y, width, height} in pixels (width/height must be positive); the rect is clamped to the image and an empty intersection fails with region_out_of_bounds; with target='game' the crop is applied inside the game process; example: {x: 0, y: 0, width: 640, height: 480}", false},
    {"max_dimension", "integer", "Applies to both targets: downscale the output image so its longest side is at most this many pixels (64-4096); never upscales (default: no scaling); with target='game' the downscale is applied inside the game process. Applied last: region crop first, then scale, then this cap — when both are given max_dimension wins and width/height report the final size", false},
    {"scale", "integer", "Applies to both targets: integer nearest-neighbour upscale factor (1-8, default: 1) applied after the region crop and before max_dimension. The editor target returns the image inline and only writes a file when save=true; game-target captures are always written to the OS cache as the transport mechanism", false},
    {"after_frames", "integer", "target='game' only: wait this many rendered frames before capturing (integer >= 0, default: 0 = capture immediately); combined with when, the frame budget must be spent first. target='editor' rejects it because the editor capture runs synchronously on the main thread and cannot yield frames. Game-target results report when_satisfied_frame and captured_frame (captured_frame > when_satisfied_frame)", false},
    {"when", "string", "target='game' only: GDScript expression evaluated once per rendered frame inside the game; the capture fires when it is true (empty string = no condition). It runs with the current scene as the base instance, so node lookups such as get_node(\"HUD/MessageLabel\").text != \"\" work directly. The result reports when_satisfied_frame (frame where the condition first held) and captured_frame (next rendered frame, read for the image; captured_frame > when_satisfied_frame), so the image reflects the state after the condition became true. A malformed expression fails immediately with a structured error (code when_parse_error) carrying the Expression error text; a condition that never becomes true returns a structured error (code when_timeout) bounded by timeout_ms. target='editor' rejects it", false},
    {"space", "string", "Editor target only: 'viewport' (default) captures the editor 2D viewport with a 3D fallback; 'window' captures the editor main window root viewport exactly as shown on screen, including docks, toolbars and the 2D grid/selection overlays", false},
    {"diff_against_last", "boolean", "Editor target only: when true the result gains a diff object comparing the final image with the previous editor capture (comparable, changed_ratio, changed_bbox, or a reason when not comparable); when the two sizes differ the shared top-left region is compared instead and the diff additionally reports size_mismatch=true plus current_size {x, y} alongside baseline_size (default: false)", false},
    {"diff_image", "boolean", "Editor target only: when true with diff_against_last, the result additionally gains diff_image_data (base64 PNG) highlighting changed_bbox on a copy of the final image; requires diff_against_last, default false = numbers only; not returned when the diff is not comparable or has no changed_bbox; counts toward the PNG/JSON response limits (default: false)", false},
    {"annotate", "boolean", "Applies to both targets: when true the output image is annotated with numbered red boxes around UI controls and the result gains an elements array of {id, path, type, text, position, size} in final-image pixels whose ids match the box numbers (text is omitted when empty, elements_truncated marks a 200-element cap); the editor target marks editor UI controls (window-level controls with space='window'), while target='game' marks Controls of the running game, annotated inside the game process (default: false)", false},
    {"annotate_nodes", "array", "Applies to both targets: array of 1-50 scene node path strings to mark with numbered blue boxes (ids count independently from the red UI-control annotate boxes, starting at 1); the editor target resolves edited-scene paths while target='game' forwards the list for the game process to resolve absolute game paths; the result gains a node_elements array of {id, path, type, ok, position, size, visible, behind?, error?} in final-image pixels (one entry per input path, per-item failures carry ok:false plus error instead of failing the call; behind marks 3D nodes behind the camera; visible:false marks skipped boxes) plus node_truncated when the shared 200-box drawing budget with annotate is exceeded; single-item errors: node not found, unsupported node type, viewport incompatible (default: absent = disabled)", false},
    {"annotate_nodes_max", "integer", "Optional self-imposed tighter cap (1-50, default: 50) on annotate_nodes length; the call fails when annotate_nodes holds more entries (default: absent = 50-entry server cap)", false},
    {"session_id", "integer", "Only for target='game': target game debugger session ID; required when multiple sessions are ready; omitted selects the only ready session", false},
    {"wait_ready", "boolean", "Only for target='game': wait for the game process to report ready (gda:ready) before failing; while the game is starting, the request is queued and replayed as soon as readiness arrives. Set false to fail immediately (previous behaviour). Default: true", false},
};

const std::vector<ParamSpec> kReviewSceneVisuallyParams = {
    {"region", "object", "Crop both captures to {x, y, width, height} in pixels (width/height must be positive); clamped per image, empty intersection fails the review call with region_out_of_bounds", false},
    {"max_dimension", "integer", "Downscale both captures so the longest side is at most this many pixels (64-4096); never upscales", false},
    {"scale", "integer", "Integer nearest-neighbour upscale factor applied before max_dimension (1-8, default: 1)", false},
    {"annotate", "boolean", "Draw numbered red UI-control boxes on both captures (default: false)", false},
    {"annotate_nodes", "array", "Array of 1-50 scene node paths drawn as blue boxes on both captures and reused as the nodes table paths; per-item failures are isolated", false},
    {"annotate_nodes_max", "integer", "Tighter self-imposed cap on annotate_nodes length (1-50)", false},
    {"include_editor", "boolean", "Include the editor capture section (default: true); false returns skipped", false},
    {"include_game", "boolean", "Include the game capture section over the runtime channel (default: true); false returns skipped; game not running returns a per-section error", false},
    {"session_id", "integer", "Target game debugger session ID for the game capture section; required when multiple sessions are ready", false},
    {"timeout_ms", "integer", "Positive timeout bounding only the game capture (default: 5000)", false},
    {"space", "string", "Editor capture space: 'viewport' (default) or 'window'", false},
    {"viewport", "string", "Editor mapping viewport: '2d' (default) or '3d'", false},
    {"index", "integer", "Editor mapping 3D viewport index (default: 0)", false},
    {"node_viewport", "string", "Nodes table viewport: 'auto' (default), '2d' or '3d'", false},
};

godot_autopilot::util::JsonValue capture_game_alias_args(const godot_autopilot::util::JsonValue &args) {
  godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
  if (args.IsObject()) {
    out = args;
  }
  out["target"] = godot_autopilot::util::JsonValue("game");
  return out;
}

godot_autopilot::util::JsonValue capture_alias_error(const std::string &message) {
  godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
  out["error"] = godot_autopilot::util::JsonValue(message);
  return out;
}

godot_autopilot::util::JsonValue capture_game_alias_validate(const godot_autopilot::util::JsonValue &args) {
  const char *allowed[] = {"timeout_ms",        "region",
                           "max_dimension",     "annotate",
                           "after_frames",      "when",
                           "scale",             "annotate_nodes",
                           "annotate_nodes_max", "wait_ready", "session_id",
                           "save",              "save_dir",
                           "confirm"};
  if (args.IsObject()) {
    for (const auto &entry : args.GetObject()) {
      bool known = false;
      for (const char *name : allowed) {
        if (entry.first == name) {
          known = true;
          break;
        }
      }
      if (!known) {
        return capture_alias_error(
            "unknown parameter for capture_game_viewport: " + entry.first);
      }
    }
  }
  if (const godot_autopilot::util::JsonValue *region = args.Find("region")) {
    if (!region->IsObject()) {
      return capture_alias_error(
          "region must be an object with numeric x, y, width and height");
    }
    const godot_autopilot::util::JsonValue *rx = region->Find("x");
    const godot_autopilot::util::JsonValue *ry = region->Find("y");
    const godot_autopilot::util::JsonValue *rw = region->Find("width");
    const godot_autopilot::util::JsonValue *rh = region->Find("height");
    if (rx == nullptr || ry == nullptr || rw == nullptr || rh == nullptr ||
        !rx->IsNumber() || !ry->IsNumber() || !rw->IsNumber() ||
        !rh->IsNumber()) {
      return capture_alias_error(
          "region must be an object with numeric x, y, width and height "
          "(width/height greater than 0)");
    }
    const double width =
        rw->IsInt() ? static_cast<double>(rw->GetInt()) : rw->GetDouble();
    const double height =
        rh->IsInt() ? static_cast<double>(rh->GetInt()) : rh->GetDouble();
    if (width <= 0.0 || height <= 0.0) {
      return capture_alias_error(
          "region must be an object with numeric x, y, width and height "
          "(width/height greater than 0)");
    }
  }
  if (const godot_autopilot::util::JsonValue *max_dimension = args.Find("max_dimension")) {
    if (!max_dimension->IsInt() || max_dimension->GetInt() < 64 ||
        max_dimension->GetInt() > 4096) {
      return capture_alias_error(
          "max_dimension must be an integer between 64 and 4096");
    }
  }
  if (const godot_autopilot::util::JsonValue *annotate = args.Find("annotate")) {
    if (!annotate->IsBool()) {
      return capture_alias_error("annotate must be a boolean");
    }
  }
  if (const godot_autopilot::util::JsonValue *nodes = args.Find("annotate_nodes")) {
    if (!nodes->IsArray() || nodes->GetArray().empty() ||
        nodes->GetArray().size() > 50) {
      return capture_alias_error(
          "annotate_nodes must be an array of 1-50 strings");
    }
    for (const auto &item : nodes->GetArray()) {
      if (!item.IsString() || item.GetString().empty()) {
        return capture_alias_error(
            "annotate_nodes must be an array of non-empty strings");
      }
    }
  }
  if (const godot_autopilot::util::JsonValue *nodes_max = args.Find("annotate_nodes_max")) {
    if (!nodes_max->IsInt() || nodes_max->GetInt() < 1 ||
        nodes_max->GetInt() > 50) {
      return capture_alias_error(
          "annotate_nodes_max must be an integer between 1 and 50");
    }
  }
  if (const godot_autopilot::util::JsonValue *after_frames = args.Find("after_frames")) {
    if (!after_frames->IsInt() || after_frames->GetInt() < 0) {
      return capture_alias_error(
          "after_frames must be an integer greater than or equal to 0");
    }
  }
  if (const godot_autopilot::util::JsonValue *when = args.Find("when")) {
    if (!when->IsString()) {
      return capture_alias_error("when must be a string");
    }
  }
  if (const godot_autopilot::util::JsonValue *scale = args.Find("scale")) {
    if (!scale->IsInt() || scale->GetInt() < 1 || scale->GetInt() > 8) {
      return capture_alias_error(
          "scale must be an integer between 1 and 8");
    }
  }
  if (const godot_autopilot::util::JsonValue *wait_ready = args.Find("wait_ready")) {
    if (!wait_ready->IsBool()) {
      return capture_alias_error("wait_ready must be a boolean");
    }
  }
  return godot_autopilot::util::JsonValue();
}

} // namespace

inline std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> make_tools() {
  std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> v;
  v.reserve(2);
  v.push_back(make_spec_tool(with_aliases(ToolSpec::builder()
      .name("capture_editor_viewport")
      .desc("Capture a viewport as a PNG image and return it inline as base64 (image content). target='editor' (default) grabs the editor 2D viewport with a fallback to the 3D viewport; use it to visually verify the scene while editing, e.g. after placing nodes or changing properties. A viewport counts as usable only when its rendered image is larger than 8 px on both sides and its visible rect is non-zero: a degenerate 2D viewport triggers the 3D fallback, and when both are unusable the call fails with a structured error — code no_scene_open when no scene is open, otherwise viewport_degenerate — carrying captured_viewport and size diagnostics instead of returning a tiny placeholder image (tightened behaviour: earlier builds returned ok with a placeholder). Optional 'space' picks what the editor target captures: 'viewport' (default) keeps the 2D viewport with 3D fallback behaviour, while 'window' grabs the editor main window root viewport exactly as shown on screen - docks, toolbars and the 2D grid/selection overlays included. The optional 'region' object {x, y, width, height} crops the captured image to that rectangle (width and height must be positive; the rect is clamped to the image, an empty intersection fails with code region_out_of_bounds), and optional 'max_dimension' (64-4096) downscales the result so its longest side is at most that many pixels; it never upscales. Both parameters apply to both targets: for target='game' the crop and downscale run inside the game process. They operate on the returned output image: the result reports the clamped 'region' when one was applied, source_width/source_height whenever the output was cropped or upscaled/downscaled, and width/height (plus 'space' on the editor target) for the final image. Optional 'scale' (integer 1-8, default 1) nearest-neighbour upscales the image after the crop and before 'max_dimension', so the cap still wins when both are given and width/height report the final size. For target='game', optional 'after_frames' (integer >= 0) waits that many rendered frames and optional 'when' (a GDScript expression re-evaluated every rendered frame against the current scene) holds the capture until the expression is true - together they capture short-lived feedback such as a 2 s banner or a 0.7 s death screen without slowing the game: act first, then capture with a condition; the condition holds on the rendered frame reported as when_satisfied_frame and the image is read on the next rendered frame (captured_frame > when_satisfied_frame), so the picture shows the state after the condition became true; a malformed expression fails immediately with a structured error (code when_parse_error) carrying the Expression error text, and a condition that never becomes true ends in a structured error (code when_timeout, plus frames_waited) bounded by 'timeout_ms' instead of hanging. target='editor' rejects 'after_frames'/'when' because the editor capture runs synchronously on the main thread. Optional 'diff_against_last' (default false) adds a 'diff' object comparing the final image with the previous editor capture: comparable plus changed_ratio and, when anything changed, changed_bbox; when the two sizes differ it compares the shared top-left region instead and additionally reports size_mismatch=true and current_size {x, y} next to baseline_size; when the images cannot be compared it returns comparable=false with a reason (no_baseline, unsupported_format or baseline_too_large). Optional 'annotate' (default false) draws numbered red boxes around UI controls and adds an 'elements' array (id, path, type, text, position, size) in final-image pixels whose ids match the box numbers, plus 'elements_truncated' when the 200-element cap was hit. It applies to both targets: the editor target annotates editor UI controls (window-level controls with space='window'), while target='game' annotates Controls of the running game inside the game process and returns the same elements table. Editor captures are not written to disk by default; pass save=true to also write the PNG under user://godot_autopilot/captures/ and receive its 'path' in the result, which also deletes the older gda_capture PNGs beyond the 20 most recent. target='game' captures the running game's root window over the runtime channel and returns data, format, width and height plus the absolute path of the PNG in the OS cache directory, along with region/source_width/source_height when the game applied them; it requires a game launched from the editor (play_editor_current_scene) whose project loads the godot-autopilot extension. Both targets keep only the 20 most recent gda_capture PNG files. Optional 'timeout_ms' applies to target='game' only (default: 5000, max: 25000; larger values are clamped to the cap). Write-tier tool (side_effect writes_file): save=true writes and prunes files under user://, and target='game' always writes a PNG in the game process; mutating side effects require confirm=true before any capture happens. Optional save/save_dir now apply to both targets: save=true (or giving save_dir) writes a persistent gda_capture_<yyyyMMdd-HHmmss>_<seq>.png copy after the image is read and returns saved_path, so target='game' no longer silently ignores save; saving is a WritesFile tier side effect.")
      .category("Capture")
      .tags({"capture", "screenshot", "viewport"})
      .side_effect(SideEffect::WritesFile)
      .flags(tool_flags::kCaptureImage)
      .params(kCaptureEditorViewportParams)
      .handler(::godot_autopilot::capture_ops::handle_capture_viewport)
      .build(),
      {
          ToolAlias{"capture_game_viewport", "capture_editor_viewport",
                    capture_game_alias_args, {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion,
                    capture_game_alias_validate},
      })));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("review_scene_visually")
      .desc("Review the edited scene and running game in one call for visual scene design: returns editor_capture (editor viewport screenshot with optional annotate/annotate_nodes), game_capture (running game screenshot over the runtime channel), nodes (get_scene_node_screen_rect table for annotate_nodes paths) and mapping (get_editor_viewport_geometry window=offset+image*scale). Each section fails in isolation with an error object instead of failing the call; pass include_editor/include_game=false to skip a capture, omit annotate_nodes to skip the nodes table (nodes reports skipped). Shares region/max_dimension(64-4096)/scale(1-8)/annotate/annotate_nodes(1-50)/annotate_nodes_max semantics with the capture tools; space/viewport/index control the editor mapping; node_viewport(auto/2d/3d) controls the nodes table; timeout_ms bounds only the game capture. Write-tier tool (side_effect writes_file), not a read-only call: with include_game left true (the default) the game always writes the capture PNG into the OS cache directory over the runtime channel; mutating side effects require confirm=true.")
      .category("Capture")
      .tags({"capture", "screenshot", "review", "scene"})
      .side_effect(SideEffect::WritesFile)
      .flags(tool_flags::kNone)
      .params(kReviewSceneVisuallyParams)
      .handler(::godot_autopilot::capture_ops::handle_review_scene)
      .build()));
  return v;
}

} // namespace capture_tools
} // namespace godot_autopilot

#endif