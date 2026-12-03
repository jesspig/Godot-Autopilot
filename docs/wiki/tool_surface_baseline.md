---
type: 基线文档
title: 工具面基线
description: 工具面当前静态基线：catalog 251（247 域 + 3 元 + system 1）、别名 317、schema 234/17、能力矩阵 562 域行 / 566 catalog 行缺失 0
tags:
  - 工具面
  - 基线
  - 审计
timestamp: "2026-12-03T12:00:00+08:00"
resource: devtools/commands/tool-audit.ts
---

# 工具面基线

> 审计日期：2026-12-03（静态复算）。数据由 `devtools/commands/tool-audit.ts` 静态解析源码生成，汇总报告见 [tool_surface_report.md](tool_surface_report.md)；本页数字均可在 [tool_catalog_baseline.json](../../tests/data/tool_catalog_baseline.json)、[tool_surface_target.json](../../tests/data/tool_surface_target.json) 与 [capability_matrix.json](../../tests/data/capability_matrix.json) 中找到来源；测试与 ctest 注册点以 [tests.md](tests.md)「数值核算总表」为准。

## 数据来源与命令

- 域工具：`src/tools/domains/*/*_tools.hpp` 的 247 个 `ToolSpec` 块，分布在 36 个域文件。
- 系统与元工具：`src/tools/base/register_all.cpp` 的 `system_status` 与 3 个 `kMeta` 工具（`search_tools` / `get_tool_detail` / `code_execute`）。
- 基线：`bun run gda-dev-tools audit-tools --baseline` → [tool_catalog_baseline.json](../../tests/data/tool_catalog_baseline.json)。
- 目标：`bun run gda-dev-tools audit-tools --target` → [tool_surface_target.json](../../tests/data/tool_surface_target.json) 与 [capability_matrix.json](../../tests/data/capability_matrix.json)。
- 查看：`bun run gda-dev-tools audit-tools --json` 直接输出完整基线。

## 基线计数（最终）

| 指标 | 数值 | 来源 |
| --- | ---: | --- |
| catalog 总数 | 251 | `catalog_total` |
| 域工具 | 247 | `domain_total` |
| 元工具 | 3 | `meta_total` |
| `system_status` | 1 | `system_total` |
| 域文件数 | 36 | `domain_count` |
| 生产别名 | 317 | `alias_count` |
| schema 非空 | 234 | `schema_non_empty` |
| schema 空 | 17 | `schema_empty` |
| 能力矩阵域行 | 562 | `row_count` |
| 含系统/元的 catalog 行 | 566 | `catalog_row_count` |
| `mapped` | 315 | `mapped_count` |
| `kept` | 251 | `kept_count` |
| `missing` | 0 | `domain_missing_count` |

- 251 落在验收区间 250–300 内；schema 空 = 未声明参数且无 action schema 的工具（17 个）。
- 317 个别名不占 catalog、不进 `catalog.search`，由 `dispatch::resolve_alias_canonical` 与 [ToolSurface](../../src/tools/base/tool_surface.hpp) 解析，经 `call.start(tool, params, confirm)` 可调用；契约见 [tool_surface_conventions.md](tool_surface_conventions.md)。
- 能力矩阵按“工具行”计数，别名按“别名条目”计数，两者口径不同，不可直接相减。

## 域分布（36 个域文件，247 工具）

| 域 | 工具数 |
| --- | ---: |
| Physics | 46 |
| Render | 29 |
| Editor | 16 |
| Nav | 14 |
| OS | 12 |
| Animation | 10 |
| Resources | 10 |
| Scripts | 10 |
| Game | 9 |
| Config | 8 |
| Display | 8 |
| Scene | 7 |
| Debug | 6 |
| Input | 6 |
| Properties | 6 |
| Audio | 5 |
| Debugger | 4 |
| GridMap | 4 |
| Image | 4 |
| InputMap | 4 |
| Mesh | 4 |
| Text | 3 |
| Theme | 3 |
| TileMap | 3 |
| Tween | 3 |
| Capture | 2 |
| C# | 2 |
| Analysis | 1 |
| Docs | 1 |
| Group | 1 |
| Log | 1 |
| SceneTree | 1 |
| SpriteFrames | 1 |
| Testing | 1 |
| Tileset | 1 |
| **合计** | **247** |

category 口径为 29 类、求和 251（含元与系统）：域与 category 并非一一对应——`Image`/`Mesh` 域工具归 Resources 类，`C#` 域归 Scripts 类，`GridMap`/`Tileset` 归 TileMap 类，`SceneTree` 归 Scene 类，`Log` 域的 `get_game_log_entries` 归 System 类；完整表见 [overview.md](overview.md) 的「CLI 工具面」。

## 副作用分布

| SideEffect | catalog（251） | 域工具（247） |
| --- | ---: | ---: |
| None | 145 | 142 |
| WritesScene | 29 | 29 |
| ModifiesWindow | 20 | 20 |
| WritesFile | 21 | 21 |
| WritesConfig | 8 | 8 |
| Destructive | 7 | 7 |
| Process | 5 | 5 |
| GameRuntime | 7 | 7 |
| CodeExecute | 5 | 4 |
| ShowsAlert | 4 | 4 |

- catalog 与域工具口径两处不同：None 145/142、CodeExecute 5/4；差异来自 3 个元工具与 `system_status`（catalog 比域工具多 3 个 None、1 个 CodeExecute）。
- 需 `confirm=true` 的高风险档 Destructive、Process、CodeExecute、GameRuntime 合计 24 个 catalog 工具，默认安全姿态未放宽。
- 逐项 `tools[]` 是当前口径；顶层 `by_side_effect` / `domain_by_side_effect` 汇总字段以逐项数组为准，权威口径见 [tests.md](tests.md)「数值核算总表」。复算命令：`bun run gda-dev-tools audit-tools --json`。

## 历史基线（演进参考）

- T-01 严格冗余基线：catalog 459（451 域 + 7 元 + `system_status`）、33 个域文件、别名 0、schema 393/66、严格冗余候选 32。
- ST-03 中间快照：catalog 308（302 域 + 5 元 + `system_status`），catalog 内新增 6 个工具（`pack_scene`、`animation_runtime`、`bake_navigation_mesh`、`astar_path`、`image_ops`、`mesh_ops`）。
- 上述历史数字只用于压缩前后对比，完整演进见 [tool_surface_report.md](tool_surface_report.md) 与 [changelog/2026-11-16-log.md](changelog/2026-11-16-log.md)；当前口径以本页「基线计数（最终）」与 [tests.md](tests.md)「数值核算总表」为准。

## 相关文件

- 审计实现：[tool-audit.ts](../../devtools/commands/tool-audit.ts)
- 注册入口：[register_all.cpp](../../src/tools/base/register_all.cpp)
- 基线数据：[tool_catalog_baseline.json](../../tests/data/tool_catalog_baseline.json)
- 目标数据：[tool_surface_target.json](../../tests/data/tool_surface_target.json)
- 能力矩阵：[capability_matrix.json](../../tests/data/capability_matrix.json)
- 别名契约：[tool_surface_conventions.md](tool_surface_conventions.md)
- 最终报告：[tool_surface_report.md](tool_surface_report.md)
