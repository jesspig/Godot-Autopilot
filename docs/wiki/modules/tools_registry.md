---
type: 模块文档
title: 工具注册表
description: ToolRegistry 单一来源、ToolSpec 数据化注册、别名解析、GCP 原生方法面、元工具、动态工具与 dispatch 预算
tags:
  - 模块
  - 工具注册
  - ToolSpec
  - 别名
timestamp: "2026-12-03T12:00:00+08:00"
resource: src/tools/
---

# 工具注册表（src/tools/ 注册管线）

> 审计日期：2026-12-03（工具面 251 = 247 域 + 3 元 + `system_status`；36 个域文件、29 个 category、317 个生产别名；schema 234 非空 / 17 空；能力矩阵 562 域行 / 566 catalog 行，mapped 315 / kept 251 / missing 0。数值统一引用 [测试体系](../tests.md)「数值核算总表」）
> 覆盖范围：`register_all.cpp/hpp`、`dispatch.cpp/hpp`、`tool_catalog.cpp/hpp`、`schema_builder.cpp/hpp`、`tool_spec.hpp`、`tool_args.cpp/hpp`、`tool_pipeline.cpp/hpp`、`tool_base.hpp`、`tool_registry.hpp`、`dynamic_spec_store.hpp`、`autopilot_tools.cpp/hpp`、`side_effect_policy.hpp`、`confirmation.hpp`、36 个域 `*_tools.hpp`，对照 `tests/unit/register_all_test.cpp`、`tests/unit/tool_registry_test.cpp`、`tests/unit/confirmation_test.cpp`、`tests/unit/tool_verdict_test.cpp`、`tests/guard/` 与仓库根 `AGENTS.md`。
> 相关页面：[ToolSpec 数据层与执行管线](../tool_base_design.md) · [别名约定](../tool_surface_conventions.md) · [测试体系](../tests.md) · [端口与实例登记](ports.md) · [工具实现 A 组](tools_ops_a.md) · [工具实现 B 组](tools_ops_b.md) · [入口与运行时](entry_runtime.md) · [架构总览](../overview.md)

## 注册管线流程

工具注册发生在 `register_all_tools()`（`src/tools/base/register_all.cpp`），唯一来源是 `ToolRegistry`：**247 个域工具 + 3 个元工具 + `system_status` = catalog 251 条**，全部为 `ToolSpec` 数据记录（`make_spec_tool` → `SpecTool`，见 [ToolSpec 数据层与执行管线](../tool_base_design.md)）。域工具定义在 `src/tools/domains/<域>/<域>_tools.hpp`（36 个域文件，共 247 条 `ToolSpec`），每域 `make_tools()` 返回 `vector<unique_ptr<ToolBase>>`；每个工具 = `const std::vector<ParamSpec>` 参数表 + 一行 `make_spec_tool(ToolSpec{...})`。

`build_registry()` 的注册顺序固定：先 add `system_status`（`kHealthProbe`，仅在 catalog 中登记、可按名调用），再逐域注册 36 个 `make_tools()`，再 add 3 个元工具（`flags = kMeta` 自动归入 meta 表），最后追加 `dynamic_specs::store()` 中的用户脚本工具（`kDynamic`）。注册末尾调 `audit_destructive_declarations(*registry)`（`src/tools/base/register_all.cpp`）：用 `side_effect_policy::destructive_suspects()` 扫描 `all_any()`，对「名字/描述像破坏性但未声明 `Destructive`」的工具写一条 Tools Warning 并记 `destructive_declaration_audit` lifecycle 事件（带 `suspects` 计数），命中即说明声明与实际语义可能不符；现有豁免见 `side_effect_policy.hpp` 的 `kDestructiveExemptions`。`refresh_derived()` 从 registry 派生 catalog、BM25 索引与 dispatch handlers。

```mermaid
flowchart TD
    A["register_all_tools"] --> B["build_registry: 新建 ToolRegistry"]
    B --> C["add SpecTool: system_status"]
    B --> D["add 36 域 make_tools: 247 个 SpecTool"]
    B --> E["add SpecTool kMeta: 3 个元工具"]
    B --> F["add 动态 spec: user tools 0..N"]
    C --> H["refresh_derived"]
    D --> H
    E --> H
    H --> I["catalog.replace_tools(all_any): 251"]
    H --> J["BM25 index.replace_entries(all_any): 251"]
    H --> K["dispatch::replace_handlers(247 + 3)"]
    H --> L["g_active_registry = registry"]
    F -. "register/unregister 后" .-> M["refresh_dynamic_tools: 重建 registry + 上述派生"]
```

- **数据记录**：`ToolSpec{name, description, category, tags, side_effect, flags, params, handler, raw_schema, aliases, examples}`；`flags` 为 `tool_flags` 位标志（`kMeta` / `kDynamic` / `kMutating` / `kObserve` / `kCaptureImage` / `kSceneTarget` / `kUndoable` / `kHealthProbe` / `kLongBlocking`，共 9 位）。`ToolRegistry::add()` 按 `flags & kMeta` 自动路由，不依赖 `dynamic_cast` 分类。
- **`side_effect`（10 值）**：`none` / `writes_file` / `writes_config` / `writes_scene` / `shows_alert` / `modifies_window` / `process` / `code_execute` / `game_runtime` / `destructive`；只读工具回显 `"none"`。高风险四类（`destructive` / `process` / `code_execute` / `game_runtime`）须在 `call.start` 带 `confirm=true`；`confirm` 只防误触，不是安全边界。分布见 [测试体系](../tests.md)「数值核算总表」。
- **schema 单一源**：`SpecTool` 构造时 `schema_ = raw_schema.IsObject() ? raw_schema : schema::build_schema(params)`；域工具与 `system_status` 均从参数表派生，3 个元工具中 `search_tools` / `code_execute` 因嵌套结构手写 JSON 存入 `raw_schema`，`get_tool_detail` 经 `build_schema`。
- **取参**：`Args`（`tool_args.hpp/cpp`）提供 `opt_*` / `require_*` / `get_*` 与 `reject_unknown()`，新增 `validate_declared()`（按参数表逐项校验必填与类型）；`null` 视为缺失，`integer` 接受整数值 double、拒绝小数与越界，`boolean` 严格。错误消息 `missing required parameter: X` / `invalid parameter: X must be a ...` 由 handler 抛出后经 dispatch 统一包装。域 handler 仍以 `args.Find(...)` 为主；但 `kDynamic` 工具已在 `SpecTool::execute()` 入口经 `spec_detail::validate_dynamic_args()` 用 `Args` 校验（必填/类型 + 拒绝未声明参数，`confirm` 例外），详见 [ToolSpec 数据层与执行管线](../tool_base_design.md)。新增域工具跟随所在域的既有写法。
- **生命周期**：`g_active_registry` 为 mutex 保护的 `shared_ptr<ToolRegistry>`；`register_all_tools` / `refresh_dynamic_tools` 每次先构建局部 registry，再经 `refresh_derived` 批量替换 catalog/index/dispatch。dispatch handler 捕获 registry 并在调用时 `find` 取工具，旧请求持有的 registry 由共享所有权延长生命周期。
- **动态工具**：`AutopilotTools`（`autopilot_tools.cpp`）把用户工具 spec 存入 `dynamic_spec_store.hpp` 的 store()（互斥保护），注册/注销后调 `refresh_dynamic_tools()` 全量重建；工具带 `kDynamic`，重名或与内置工具碰撞拒绝。目录批量注册入口 `rescan(directory)`（默认 `res://addons/godot-autopilot-tools`；前缀校验、256 文件、深度 8、逐文件错误隔离，返回 `scanned` / `registered` / `failed` / `errors`）。

## 三层结构

| 层 | 载体 | 数量 | 内容 |
|---|---|---|---|
| 单一来源层 | `ToolRegistry`（`g_active_registry`） | **251** | `all()`=247（域工具）+ `all_meta()`=3 + `system_status` 1 |
| 目录层 | `ToolCatalog`（派生） | **251** | 247 域 + 3 元 + `system_status` |
| 分发层 | `dispatch::g_handlers` + `g_meta_handlers`（派生） | **251** | 247 域/系统 + 3 元 |

`ToolCatalog` 由 `refresh_derived` 对 `all_any()` 逐一 `make_tool_info` 派生，`dynamic` / `mutating` 字段来自 `tool_flags`。CLI 的 `gda search` / `gda describe` / `gda tools list` 均基于该 catalog 的现场查询；工具数量、schema 与别名不写死在技能或文档中，以运行时为准。

## 生产别名（317）

- 别名由 `ToolSpec.aliases` 随工具进入 `ToolRegistry::aliases_`；不占 catalog、不进 `search_tools` 的 BM25 索引，也不改变 `tool_count`。
- 解析入口是 `dispatch::resolve_alias_canonical(name)` 与 `ToolSurface` 的别名视图：按 canonical 名查找 handler；`apply_alias_args` 适配参数并保留 `confirm=true`，`apply_alias_result` 投影结果并在顶层追加 `deprecated_alias` / `canonical_name` / `alias_removal_version` / `deprecated_since`。
- `get_tool_detail(alias)` 返回 canonical 工具详情，并在顶层附同样的弃用字段；命中别名写一条 `Warning` 级 Tools 日志。
- 契约见 [工具面别名约定](../tool_surface_conventions.md)；数值以 [测试体系](../tests.md)「数值核算总表」为准。

## GCP 原生请求面

CLI 与插件之间只有 GCP 原生 IPC：长度前缀 JSON 帧（4 字节大端长度，单帧 4 MiB），Windows loopback TCP / POSIX AF_UNIX。CLI 首帧发鉴权请求，插件回 `auth_response`；之后请求体为 `{v:1,kind:"request",id,instance_id,method,params:[{key,value,typed_value?}],trace,deadline_ms}`。现役方法只有 `hello`、`capabilities.get`、`catalog.list`、`catalog.search`、`catalog.describe`、`call.start`、`call.get`、`events.subscribe`、`events.resume`。

- 工具发现走 `catalog.list` / `catalog.search` / `catalog.describe`，工具调用走 `call.start` 提交任务、`call.get` 取回任务结果；`confirm` 随 `call.start` 的参数传入。
- `call.start` / `call.get` 构成任务生命周期：提交返回 `task_id`，查询按 `task_id` 获取状态与结果；内部延迟标记 `__gda_job_task` 仅用于 dispatch 的 deferred 判定，不是公开的等待协议。
- 没有工具代理入口或批量编排元工具；领域工具与 `system_status` 均按 canonical 名经 `call.start` 直达，别名在 dispatch 层解析。
- 原生帧的鉴权、大小与端点字段见 [端口与实例登记](ports.md) 与 [CLI 载体](cli.md)。

## 元工具与系统状态

3 个元工具均为 `SpecTool` + `flags = kMeta`，`g_meta_handlers`（`refresh_derived` 从 `all_meta()` 派生）供分发层复用。

| 元工具 | 职责 |
|---|---|
| `search_tools` | BM25 检索真实工具；`limit` 默认 20、`0` 全量、负值报 `invalid parameter`；`categories=true` 返回分类计数。`list_categories` 是其别名 |
| `get_tool_detail` | 获取单个 canonical 工具的完整 schema；传别名返回 canonical 详情并附弃用字段 |
| `code_execute` | 执行任意 GDScript；支持 `function_name`、`timeout_ms`、`auto_owner`、`confirm` |

- `system_status` 是 `SpecTool`、非元工具，仅在 catalog 登记，可按名调用；返回 `version` / `port` / `uptime_seconds` / `running` / `tool_count`（251）/ `queue_depth` 与 `main_thread` 对象（`last_drain_age_ms` / `queue_depth` / `queue_cancelled` / `queue_rejected_full` / `oldest_pending_ms`）。`ping` 是其别名。
- 元工具处理器用请求 id 建立 `monitor::RequestScope` 并经 `tools::RequestSpanGuard` 压入请求 span，使「原生请求 → 工具调用」trace 端到端关联。
- 截图定型按工具名判定，仅 `capture_game_viewport` / `capture_editor_viewport` 走 `finalize_capture_response`，不再以结果含 `path` 推断。直连工具回调也会在 `dispatch::has_deferred_marker()` 命中时统一 `resolve_deferred_wait()`（含 `csharp_build` → `editor_ops::wait_csharp_build` 分支）。

## 任务、确认与技能

- **任务生命周期**：`call.start` 提交调用返回 `task_id`，`call.get` 按 `task_id` 查询状态与结果；`events.subscribe` / `events.resume` 承载运行期事件流。CLI 的 `gda job` 命令族面向这些任务与事件，不使用协议侧任务扩展。
- **确认**：高风险 `side_effect` 的工具在 `call.start` 未带 `confirm=true` 时返回 `confirmation_required`（`src/tools/base/confirmation.hpp`）；CLI 侧 `--confirm` 映射到该参数，拒绝时未提交调用。
- **进度**：CLI `--progress` 将 stderr 诊断作为本地观测输出，不依赖协议侧 progress 通知。
- **Skills**：技能书经 CLI `gda skills list|show` 发现与安装；协议侧资源注册已下线，历史背景见 [release-notes/0.3.6.md](../../release-notes/0.3.6.md)。
- `gda status --format json` 的连接记录暴露实例与本机端点信息，脚本据此选择命令。

## Schema 统计口径

- 非空判定：`input_schema.properties` 存在且为非空对象；空 schema 仍保留空 `properties` 对象。当前基线 **251 = 234 非空 + 17 空**（`tests/data/tool_catalog_baseline.json` 的 `catalog_total` / `schema_non_empty` / `schema_empty`，由 `tests/support/tool_catalog_baseline.cpp` 读取，`register_all_test.cpp` 的 `SchemaStatisticsBaseline` 断言）；复算命令见 [测试体系](../tests.md)「数值核算总表」。
- 能力矩阵：`tests/data/capability_matrix.json` 记录 562 域行 / 566 catalog 行，mapped 315、kept 251、missing 0；该数值由守卫静态核对，不在本页另立口径。
- 全部 schema 由 `SpecTool` 构造期生成：域工具与 `system_status` 经 `schema::build_schema(params)`；`search_tools` / `code_execute` 手写 JSON 存 `raw_schema`。schema_builder API 面为 `ParamDef`、`build_schema(initializer_list<ParamDef>)`、`build_schema(const std::vector<ParamDef>&)`、`add_required_flag`。
- `search_tools` 的 `limit`：默认 **20**（空 query 与 BM25 结果都受限），`limit:0` 返回全量，负值或非整数返回 `invalid parameter: limit must be a non-negative integer`；遍历/契约测试必须显式传 `limit:0`。
- `ParamSpec` 的 `type` 支持 `string` / `number` / `integer` / `boolean` / `object` / `array` / `json`。`json` 表示接受任意 JSON 值（标量、数组、对象、null）：`schema::build_schema` 对该参数不写 `type`（只保留 `description`），值是否合法由 handler 自行校验。
- 数值以运行时统计为准；本页不复制遍历/测试计数，统一见 [测试体系](../tests.md)「数值核算总表」。

## 分发与错误路径（dispatch.cpp）

- `call_handler`：编辑器队列缺失/关闭/已满时返回结构化 `queue_unavailable`（`retryable=true`，不进入等待）；在主线程直接 `call_handler_impl`；非主线程经 `run_on_main_thread_with_budget`（内部 `submit_tracked` + 按 flags 决策的等待预算）排队执行。handler map 在锁内替换、复制后锁外执行。
- 主线程等待预算按工具 flags 决策：`kLongBlocking`（`code_execute`）用 29000ms（env `GODOT_AUTOPILOT_LONG_BLOCKING_TIMEOUT_MS`，钳制 `[1000, 29000]`）、`kHealthProbe`（`system_status` / `ping`）用 5000ms（env `GODOT_AUTOPILOT_HEALTH_TIMEOUT_MS`）、其余默认 27000ms（env `GODOT_AUTOPILOT_DISPATCH_TIMEOUT_MS`）。
- 等待超时先 `CommandQueue::cancel(id)` 取消未执行任务，返回结构化 `main_thread_timeout`（`retryable=false`，含 `tool` / `waited_ms` / `queue_depth` / `oldest_pending_ms` / `last_drain_age_ms` / `cancelled` / `cancelled_before_execution`），并直写一条 `dispatch_timeout` trace 与 Transport Warning。`code_execute` 的 `timeout_ms` 上界取 `min(27000, 生效长阻塞预算)`。
- 查找顺序：`g_handlers`（247 项）→ 命中即执行；异常分两路——`std::exception` 透出 `ex.what()`，其余按 `unexpected C++ exception` 兜底；两条路径均记 `error_code="internal"` 的 TraceEvent 与 Tools 日志；未命中再查 `g_meta_handlers`（3 元）；否则返回 `domain tool 'X' not found — use search_tools to discover available tools`。
- 导出保护：全部 3 个元工具与直连工具回调前置 `ExportGuard::is_exporting()` 检查，命中返回 `export_blocked_result()`。
- trace 上下文：提交前 `capture_trace_context()`、主线程 lambda 内用 `ScopedTraceContext` 恢复，并按 `steady_clock` 计算排队等待；`call_handler` 捕获/恢复 `request_id`，handlers 互斥锁用 `LockProbe`（阈值 5ms，超阈值才记录）。
- 无统一 `tool_execute` / 参数校验器 / REST 信封：`call.start` 直接走 `dispatch::call_handler`，导出拦截在回调入口、参数校验由 handler 内的 `Args` 抛错兜底、高风险工具由 `confirm=true` 在执行前拦截。

## 命名与类别

- 247 个域工具名全部匹配 `^[a-z0-9_]+$`（小写 snake_case）；绝大多数首段为动词（create/get/set/add/remove/apply/intersect/play/stop/save/seek/move/warp/…），5 个名词置首的既有例外：`property_get` / `property_set` / `property_get_list`、`signal_connect` / `signal_disconnect`。
- 当前 29 个 category；逐类分布与域文件对应关系见 [架构总览](../overview.md)「工具面」。
- 新增副作用工具只需在 `ToolSpec` 填对应 `side_effect` + `kMutating`（可选 `kDynamic` 由动态注册自动置位）；高风险工具自动要求 `confirm`，无需另改授权表。

## 出站链接

- [ToolSpec 数据层与执行管线](../tool_base_design.md)
- [工具面别名约定](../tool_surface_conventions.md)
- [测试体系](../tests.md)
- [端口与实例登记](ports.md)
- [工具实现 A 组](tools_ops_a.md)
- [工具实现 B 组](tools_ops_b.md)
- [入口与运行时](entry_runtime.md)
- [架构总览](../overview.md)
- [安全边界与并发契约](../security_contract.md)
