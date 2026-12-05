---
type: 项目总览
title: 项目总览
description: 项目定位、整体架构、技术栈与目录结构的权威总览
tags:
  - 总览
  - 架构
  - 技术栈
timestamp: "2026-12-03T12:00:00+08:00"
resource:
  - README.md
  - README.zh-CN.md
  - INSTALL.md
  - src/
---

# 项目总览（Overview）

> 审计日期：2026-12-03（传输面按 GCP 原生 IPC 改写；工具面与数值口径见 [tests.md](./tests.md)）

## 项目定位

Godot-Autopilot 以 **GDExtension 插件**形式**进程内加载到 Godot 编辑器**，在原生引擎 API 层面把 AI Agent 与 Godot 连接（场景树、物理服务器、渲染服务器、音频、导航、输入模拟、脚本执行等），而非模拟用户 UI 操作。控制面为 **GCP 原生 IPC**：长度前缀 JSON 帧、令牌认证，Windows 走 loopback TCP、POSIX 走 AF_UNIX。

- **进程内 GDExtension**：插件随编辑器启动而启动、随编辑器关闭而停止，无独立桥接进程（`src/main.cpp` 的 `GDExtensionEntryPoint` 注册 `GodotAutopilotPlugin`，`_enter_tree()` 中创建并启动 `ServerContext`）。
- **产物名**：`godot-autopilot`（`.dll` / `.so` / `.dylib` + `.gdextension`），部署目录为目标 Godot 工程的 `addons/godot-autopilot/`。
- **示例工程（可选）**：仓库不内置示例；`bun run gda-dev-tools deploy --project <dir>` 可部署到任意 Godot 工程，未传 `--project` 时递归发现 `examples/` 下的比赛最终项目并跳过 intake 与 e2e 沙盒。`jam` 抽题生成 `examples/<theme_id>/project/` intake，`jam create` 创建 `<slug>-<hash8>` 比赛项目，`jam e2e` 管理固定沙盒 `examples/e2e`（每轮重置）。程序化测试不依赖抽题，只有生成器单测在临时目录覆盖。详见 [gamejam.md](gamejam.md)。

## 核心能力

### 调用通道（GCP 原生 IPC）

传输面只有 GCP 原生 IPC：4 字节大端长度前缀的 JSON 帧（单帧上限 4 MiB），Windows 为 loopback TCP、POSIX 为 AF_UNIX。首帧为 `{v:1,kind:"auth",id,params:{gda_token}}`，插件回 `auth_response`；其后请求为 `{v:1,kind:"request",id,instance_id,method,params:[{key,value,typed_value?}],trace,deadline_ms}`。方法面为 `hello`、`capabilities.get`、`catalog.list`、`catalog.search`、`catalog.describe`、`call.start`、`call.get`、`events.subscribe`、`events.resume`。插件只写 per-instance 记录 `<gda_home>/projects/<项目>/instances/*.json`，其 `endpoints.ipc` 给出 kind/path|host+port/token/protocol/framing/auth/version 等字段；CLI 从该记录取真实端点，用 `--id` / `--socket` / `--project` 或 cwd 选择目标，`--port` 只报用法错误。实现见 `src/core/control/gcp_dispatcher.cpp`、`src/core/protocol/gcp_envelope.cpp`、`src/core/transport/ipc_transport.cpp`、`src/core/transport/ipc_framing.cpp`、`src/core/transport/ipc_endpoint.cpp`。

### 工具面：catalog 251 = 247 域工具 + 3 元工具 + `system_status`

数值以 `src/tools/base/tool_spec.hpp`（`ToolSpec` 数据层）、`src/tools/base/tool_registry.hpp`（`ToolRegistry` 单一来源）与 `src/tools/domains/*/*_tools.hpp`（247 个域工具的 `make_tools()`，每工具一份 `ToolSpec`）为准；catalog/index 251 条目由 `src/tools/base/register_all.cpp` 从 registry 派生；`get_active_registry()` 暴露活跃 registry，数量随插件版本变化，运行时可经 `catalog.list` / `catalog.search` / `catalog.describe` 确认。工具名遵循 `<动词>_<类别>_<维度>_<对象>_<修饰>`（动词置首，snake_case）；合并后的 action 工具用 `action` 参数区分动作，单工具最多 8 个 action。

**3 个元工具**（`SpecTool` + `tool_flags::kMeta`，见 `src/tools/base/register_all.cpp`）：

| 元工具 | 职责 |
|---|---|
| `search_tools` | BM25 关键词检索真实工具；别名不入索引，按 category 过滤 |
| `get_tool_detail` | 获取单个 canonical 工具的完整 schema；传别名返回 canonical 详情并附 `deprecated_alias` / `canonical_name` |
| `code_execute` | 执行任意 GDScript（临时 Node + `_run()`，可选 `function_name` 多函数模式） |

**247 个领域工具**（经 `call.start(tool, 参数, confirm)` 调用、`call.get(task_id)` 取回，`g_handlers` 映射分发；36 个域文件，29 个 category），按 category 分布如下（两列合计 251，含 3 元与 `system_status`；`Image`/`Mesh` 两个新域的工具归 Resources 类，`C#` 域归 Scripts 类，`GridMap`/`Tileset` 归 TileMap 类，`SceneTree` 归 Scene 类，故 category 数少于域文件数）：

| 类别 | 数量 | 类别 | 数量 |
|---|---:|---|---:|
| Physics | 45 | Render | 29 |
| Resources | 18 | Editor | 16 |
| Navigation | 14 | Scripts | 13 |
| Game | 12 | OS | 11 |
| Animation | 10 | Input | 10 |
| Scene | 8 | Display | 8 |
| TileMap | 8 | Config | 8 |
| Debug | 7 | Properties | 6 |
| Audio | 5 | System | 3 |
| Debugger | 4 | Text | 3 |
| Theme | 3 | Capture | 2 |
| Meta | 2 | Analysis | 1 |
| Docs | 1 | Group | 1 |
| SpriteFrames | 1 | Testing | 1 |
| Monitor | 1 |  |  |

（`System` 3 = `code_execute` + `system_status` + `get_game_log_entries`（Log 域，归 System 类），`Meta` 2 = `search_tools`/`get_tool_detail`；域文件口径的 36 个域计数见 [tool_surface_report.md](./tool_surface_report.md)「按域计数」。）

**生产别名 317** 不占 catalog、不进 `search_tools`，由 `dispatch::resolve_alias_canonical` 与 `ToolSurface` 解析到 canonical，响应顶层附 `deprecated_alias` / `canonical_name` 等字段；schema 统计 234 非空 + 17 空（空 = 无参数且无 action schema）；能力矩阵 562 域行 / 566 catalog 行，mapped 315、kept 251、missing 0。`system_status`（版本/运行时长等，仅 catalog 条目，可按名调用）；`ping` 是其别名。只读工具回显 `"none"`（`side_effect_name(SideEffect::None)`）；`code_execute` 声明为 `code_execute`（`SideEffect::CodeExecute`）。内部 `__gda_job_task` 只是 deferred 标记，对外的任务生命周期是 `call.start` / `call.get`。







当前工具发现与调用入口为 `catalog.list` / `catalog.search` / `catalog.describe` → `call.start` / `call.get`；历史背景见 [release-notes/0.3.6.md](../release-notes/0.3.6.md)（历史 changelog 不改写）。

### 运行时桥接（game_* 工具）

编辑器侧的 GDA 控制面与游戏运行时进程经 EngineDebugger 消息通道（`gda:request` / `gda:response` / `gda:ready`）双向通信，`src/runtime/`（`game_bridge.cpp` / `game_bridge_input.cpp` / `game_bridge_eval.cpp` / `game_bridge_verify.cpp` + `gda_protocol.hpp`）实现输入模拟、GDScript 求值、截图捕获、日志/错误回传、场景树查询与 SceneTree 操作（09-29 新增 `scene_tree` op）等 op；游戏工具默认 `wait_ready=true`——游戏已启动但未就绪时请求排队、收到带场景就绪（`scene_ready`，当前场景已入树）的 `gda:ready` 后自动重放，无游戏进程时立即返回 `game not running: ...`。工具侧封装见 `game_*` / `get_game_log_entries` 等。详见 [modules/entry_runtime.md](./modules/entry_runtime.md)。

### 编辑器 UI

- 自定义底部日志面板 `GdaLogDock`（"GDA Log"）：按 LogLevel/LogCategory 过滤、文本搜索（09-21 起同时匹配 message 与 detail）、折叠重复、Detail 显示诊断 detail、Open Logs 打开工程级日志目录（`<集中根>/projects/<项目名>-<路径哈希前 8 位>/logs`）、Open Traces 打开同工程 `traces` 目录与 Trace 视图（日志行带可点击 `[trace]` 标记，按 trace_id 渲染结构化事件列表，默认关闭）。"Show timestamps" 开关控制每条日志的 `[HH:MM:SS]` 本地时间前缀，经 `<集中根>/config.json`（默认 `~/.godot-autopilot/config.json`）的 `show_time` 键持久化；新路径缺该键时回退旧 `user://godot_autopilot/config.json`。折叠重复日志时，除条数外始终显示最新一条的时间，不受总开关控制。
- 编辑器 UI 当前仅有 `GdaLogDock`：连接由 `gda status --format json` 的连接记录确认，高风险工具由 `confirm=true` 控制，技能通过 `gda install skills` 安装。
- `ExportGuard`：导出期间拒绝领域工具调用（返回 `{"error":"editor is exporting; retry after export completes"}`）；导出期仅保留工具调用入口，`call.start` 同受拦截。导出标志为**实例级**——每个 `ExportGuard` 实例各持一份 `ExportState`，`is_exporting()` 遍历实例注册表，任一实例处于导出期即返回 true。

### Computer Use grounding（09-15）

- **编辑器 UI 语义自动化**：`get_editor_ui` 的 `action=elements` 枚举编辑器控件（语义 path / 类型 / 文本 / tooltip / 客户区矩形 / window_id，支持 `query`/`type_filter`/`interactive_only`/`max_elements`），`action=hit` 返回某客户区点下的控件链（最上层优先）；动作侧 `editor_ui_action` 的 `action=click`（按 path 点击，支持 `button`/`double_click`/`warp`/`observe`）、`action=type`（聚焦并整体注入文本，可选 `submit`/`observe`）、`action=shortcut`（解析 `ctrl+s` 形式快捷键并注入），原始坐标回退为 `input_mouse` 的 `click`/`scroll`/`drag` 与 `input_text` 的 `type`。
- **坐标映射**：`get_editor_ui` 的 `action=geometry` 给出视口图像→窗口客户区的 `window = offset + image * scale` 映射（2D 另含 canvas origin/zoom），`get_scene_tree` 的 `paths` 把编辑场景节点映射到客户区坐标（2D/3D 自动或强制，Control 附 rect，顶层 `mapping` 用于截图像素换算），`get_display_info` 的 `action=window` 返回窗口客户区矩形与所在屏幕几何/缩放（桌面坐标与客户区坐标互转）。
- **截图增强**：`capture_editor_viewport` 支持 `space`（`viewport`/`window`）、`region`（裁剪）、`max_dimension`（等比缩小、不放大）、`annotate`（编号红框 + elements）与 `diff_against_last`（与上次编辑器截图比较 changed_ratio/changed_bbox；尺寸不同时按公共左上区域比较并返回 `size_mismatch`/`current_size`；不可比较返回 `comparable=false` 与 `reason` ∈ {`no_baseline`, `unsupported_format`, `baseline_too_large`}）。
- **游戏侧**：`game_input` 的 `queue`/`sequence` 支持 wheel（`direction`/`amount` 或 button_index 4-7）与单步 `mouse_motion`；`capture_editor_viewport` 的 `target=game` 在游戏进程内执行 `region`/`max_dimension`，`annotate` 为游戏 Control 画编号框；`click_game_ui_element` 按节点 path 在游戏进程内完成枚举+坐标注入（一次协议往返，避免主线程死锁），受 `game_runtime` 高风险确认约束（`confirm=true`）。

## 技术栈

| 层次 | 技术 | 来源 |
|---|---|---|
| 引擎 | Godot 4.x GDExtension（目标 4.7，见 `.gdextension` 的 `compatibility_minimum`） | `devtools/lib/gdextension.ts` |
| 绑定层 | godot-cpp，tag `10.0.0-stable`，submodule commit `507ed9d` | `third_party/godot-cpp`、`cmake/Dependencies.cmake` |
| 本机协议 | GCP 原生 IPC：长度前缀 JSON 帧（4 字节大端长度，单帧 4 MiB），Windows loopback TCP / POSIX AF_UNIX | `src/core/control/gcp_dispatcher.cpp`、`src/core/protocol/gcp_envelope.cpp` |
| 传输 / 异步 | GDA 自研网络栈（IPC 监听与泵线程，无 HTTP server） | `src/core/transport/ipc_transport.cpp` |
| JSON | `util::JsonValue`（GDA JSON 门面，自研解析器） | `src/util/variant_json.cpp` |
| 构建 | CMake 3.28+（`cmake_minimum_required(3.28...4.2)`）、C++17、生成器双路径预设（有 ninja 用 `debug`/`release`，无则 `debug-portable`/`release-portable`） | 根 `CMakeLists.txt`、`CMakePresets.json`、`devtools/lib/config.ts` |
| 编译 | 优先 Clang/clang-cl 自动探测，MSVC/GCC 回退；sccache/ccache、LTO（ThinLTO/LTCG/IPO）、Unity 构建、作业池（仅 Ninja 注册）、按 ninja 可用性自动选预设 | `cmake/BuildOptimization.cmake`、`devtools/lib/cmake.ts` 等 |
| 测试 | googletest（`third_party/googletest` 子模块，tag `v1.15.2` / commit `b514bdc`；单元 + 集成两层 gtest，程序化四层口径见 [tests.md](./tests.md)） | `tests/` |

构建优化参数分两类：`GDA_COMPILE_JOBS`、`GDA_LINK_JOBS` 支持 CACHE（`-D`）与进程环境变量双通道；其余（`GDA_UNITY_BUILD`、`GDA_UNITY_BATCH_SIZE`、`GDA_MAX_COMPILE_MEM_MB`、`GDA_MAX_LINK_MEM_MB`、`GDA_UNITY_MEM_MB`）仅支持 `-D` CACHE 参数；`GDA_ARCH`、`GDA_IS_CI` 为探测结果变量，`GDA_CCACHE`/`GDA_SCCACHE` 为 `find_program` 探测结果（均非用户配置入口）。详见 [build.md](./build.md)。

## 目录结构

```text
Godot-Autopilot/
├── CMakeLists.txt              # add_library(godot-autopilot SHARED ...)，新 .cpp 必须登记
├── CMakePresets.json           # 6 个 configure 预设：base-debug/base-release（hidden 基座）+ debug/release（Ninja）+ debug-portable/release-portable（平台默认生成器）
├── INSTALL.md                  # 一键脚本、Release 手动安装、源码构建与 Agent 安装流程
├── README.md / README.zh-CN.md / README.zh-TW.md / README.ja.md / README.ko.md
├── devtools/                   # 开发链 Bun/TS 实现：main.ts + tui.ts + lib/{config,cmake,gdextension,zip,jam_projects}.ts + commands/{build,deploy,clean,package,package-check,test,jam}.ts + data/gamejam/ + templates/gamejam/
├── scripts/                    # 安装与发布辅助脚本：install.ps1 / install.sh
├── cmake/                      # 构建模块：Dependencies / BuildOptimization / Lto / Cache / CompilerOptions / Platform / skill_gen
├── tools/                      # 构建辅助脚本：embed_skills.ts（经 cmake/skill_gen.cmake 调用，构建期嵌入 skill 内容）
├── third_party/                # git submodule 依赖：godot-cpp / googletest（版本由 gitlink commit 锁定，见 .gitmodules）
├── src/
│   ├── main.cpp                # GDExtension 入口 + GodotAutopilotPlugin(EditorPlugin) 生命周期
│   ├── core/                   # 基础设施：CommandQueue(header-only)、config、LogSystem、ModeDetector、
│   │                           #   ResourceRegistry、SceneDirtyTracker、ExportGuard、ServerContext、PluginConfig、EditorReadiness、EditorCoords、LogPersist、TraceRecorder、SanitizePolicy、Monitor、MonitorEnv、PerfSampler；控制面在 core/control（GCP 派发/目录/调用/任务/事件）、协议在 core/protocol
│   ├── tools/                  # 领域工具：当前按 `Get-ChildItem src/tools -Recurse -File -Filter *.cpp | Measure-Object` 复算（domains/*/*_ops + base/register_all、dispatch、tool_args、tool_pipeline 等）、
│   │                           #   36 个域 _tools.hpp（247 条 ToolSpec，317 个别名）+ tool_spec.hpp / tool_registry.hpp / dynamic_spec_store.hpp /
│   │                           #   ready_policy.hpp（游戏通道就绪决策，header-only）/ autopilot_tools.{hpp,cpp}（用户脚本动态工具 API）；header-only helper：batch_verdict（批量结果判定）、call_depth_guard（调用深度）、job_wait（deferred 标记）
│   ├── runtime/                # 游戏运行时桥接：game_bridge(±input/eval/verify) + gda_protocol.hpp
│   ├── csharp_bridge/          # C# 反射桥源码（6 个 .cs）：GdaCSharpBridge / GdaCSharpRuntime / BridgeCall / BridgeGetSet / BridgeConvert / BridgeEvents；静态 Interlocked token 分配、unsubscribeAll() 与 _ExitTree() 解绑
│   ├── ui/                     # 编辑器 UI：gda_log_dock
│   └── util/                   # 通用编译单元：variant_json、bm25_index、error_util、readback_util、scene_verify、
│   │                           #   skill_gen、skill_content_generated（构建期嵌入薄胶水）；共 30 个文件（7 cpp + 23 hpp）
│   │                           #   本轮新增 header-only helper：hash_util（摘要/哈希）、input_guards（取参与输入校验公共守卫）、string_util（大小写与字符串公共函数）；另有 core/path_util 提供原子写与路径工具
├── skills/                     # 插件技能卡源（1 张入口卡 + 23 篇 references，含 8 个 recipe；共 24 个 .md；SKILL_COUNT=1 指技能书册数）
├── cli/                        # CLI 载体（Bun + TS 源码直跑，零运行时依赖）：cli/bin/gda.ts 入口 + cli/src/（含 ipc/ 本机通道、commands/）+ cli/tests/（69 个 *.test.ts，数值见 tests.md 数值核算总表）
├── tests/                      # 单元/边界/集成 gtest 目标 + support/ 夹具 + guard/ 源码守卫（含 no_python_guard）+ gcp_contract 目标（数值见 tests.md 数值核算总表）
├── docs/                       # 本知识库（docs/wiki/，含 modules/、plans/、changelog/）
├── package.json                # CLI 包定义（name godot-autopilot-cli，bin gda → cli/bin/gda.ts，scripts.gda-dev-tools → devtools/main.ts，零运行时依赖）
├── bun.lock                    # CLI devDependency 锁（@types/bun + typescript）
└── examples/                   # 本地示例/e2e 工程（不入库；按 <主题>/<项目> 嵌套；deploy/clean 递归发现并跳过 intake；jam 生成 intake 与最终项目）
```

各子目录职责详见 [modules/](./modules/) 页面。

## 整体架构

```mermaid
flowchart LR
    Host[CLI 客户端: gda / Agent] -->|GCP 原生 IPC 长度前缀 JSON 帧| GCP[GCP 控制面线程<br/>auth → request]
    GCP -->|catalog.* / call.start / call.get| Q[CommandQueue 互斥队列]
    Q -->|_process 每帧 drain()| Main[Godot 主线程]
    Main --> API[Godot API / 场景 / 引擎]
    Main --> Dock[GdaLogDock 日志面板]
    Main -->|engine-debugger 通道| Runtime[游戏运行时进程<br/>game_bridge 桥接]
    GCP -->|call.get 返回任务结果| Host
```

- **线程模型**：所有 Godot API 调用必须经 `CommandQueue` 在主线程执行（`submit()` 或带预算的等待入口 `dispatch::run_on_main_thread_with_budget` / `dispatch::run_bounded_on_main_thread`）——控制面线程直接调用会崩溃。`dispatch::call_handler` 按 `is_main_thread()` 决定直接执行或入队等待（`src/tools/base/dispatch.cpp`）；非主线程调用经 `run_on_main_thread_with_budget` 设主线程等待预算（默认 27000ms、健康探针 5000ms、长阻塞 29000ms（常量 `GDA_DISPATCH_WAIT_LONG_BLOCKING_MS = GDA_DISPATCH_WAIT_MAX_MS`，env `GODOT_AUTOPILOT_LONG_BLOCKING_TIMEOUT_MS` 可下调）），超时取消未执行任务并返回 `main_thread_timeout`；`call.start` / `call.get` 任务编排在 GCP 控制面线程执行（等待游戏响应/截图定型不阻塞主线程消息泵），其内部经 dispatch 把领域工具 handler 路由回主线程。排空点唯一：`GodotAutopilotPlugin::_process()` 先调 `perf_sampler::tick(delta)`（周期采样与请求超时看门狗），再调 `LogPersist::flush_on_main_thread()`（本地持久化写盘），最后 `s_queue.drain()`（`src/main.cpp`）。
- **生命周期**：`GDExtensionEntryPoint` → SCENE 级别（非编辑器进程注册桥接监听）/ EDITOR 级别（注册 6 个类：4 个插件/UI 类 + 2 个调试器捕获类，随后 `add_by_type`）→ 插件 `_enter_tree()` 建 UI、启 `ServerContext` → `_exit_tree()` 逆序清理。`gda_cmdline_mode()`（`GDA_FORCE_HEADLESS=1` 时禁用）下跳过 UI 与服务器。
- **观测/日志**：`LogCategory { System, Transport, Tools, Resources, Prompts }` 五类、`LogLevel { Debug, Info, Warning, Error }` 四级，内存环形缓冲上限 10000 条（另有 `log_detailed` 诊断 detail 与 `trace_id`/`span_id` 关联字段）；09-21 起所有埋点统一经 `src/core/monitor.*` 门面写入（可被控制面 worker 线程调用），工具/协议请求/生命周期/数据流/性能/持久化健康等事件由 `TraceRecorder` 记录（容量 20000，`kind` 区分类型、`request_id` 串联端到端），`perf_sampler` 主线程周期采样、`monitor_env` 写 `kind=snapshot`；经 `LogPersist` 在主线程 flush 落盘到工程级目录（`<集中根>/projects/<项目名>-<路径哈希前 8 位>/logs/` 人类可读、`<集中根>/projects/<项目名>-<路径哈希前 8 位>/traces/` 结构化 jsonl，schema v2），默认脱敏。

## 命名约定

| 项 | 约定 |
|---|---|
| 命名空间 | `godot_autopilot`（部分子模块用子命名空间，如 `dispatch`、`resource_registry`、`scene_dirty_tracker`、`runtime::game_bridge`） |
| 工具命名 | `<动词>_<类别>_<维度>_<对象>_<修饰>`（动词置首，snake_case，如 `create_scene_node`、`property_set`、`resource_query`）；合并工具用 `action` 参数区分动作 |
| 代码前缀 | 常量 `GDA_`（如 `GDA_DEFAULT_PORT`）；运行时环境变量 `GODOT_AUTOPILOT_PORT`/`GODOT_AUTOPILOT_HOST`（仅被检测并拒绝）、`GDA_FORCE_HEADLESS` |
| 产物 | `godot-autopilot`（库名/插件目录/`.gdextension` 名） |
| 端口 | IPC TCP 绑 `127.0.0.1:0`（端口由 OS 分配），POSIX 用 AF_UNIX；真实端点从 `ipc_transport` / per-instance 记录读取。`ServerContext` 固定 `127.0.0.1`、`GDA_DEFAULT_PORT=9527`；`GODOT_AUTOPILOT_PORT`/`GODOT_AUTOPILOT_HOST` 仅被检测并拒绝（`transport_env_refused`），CLI `--port` 报用法错误 |

## 关键数字速查

数值（工具总数、schema 基线、单元/集成用例数、ctest 注册点、CLI 单测数、守卫等）以 [tests.md](tests.md)「数值核算总表」为唯一权威，本页不复制。端口与端点、派发预算、`code_execute` 超时等硬事实见上文各对应小节。

## 相关页面

- 构建与部署：[build.md](./build.md)
- 测试体系：[tests.md](./tests.md)
- 核心模块：[modules/core.md](./modules/core.md)
- 入口与运行时桥接：[modules/entry_runtime.md](./modules/entry_runtime.md)
