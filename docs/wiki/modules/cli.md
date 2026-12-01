---
type: 模块文档
title: CLI 载体（gda）
description: Bun + TypeScript 源码直跑的 CLI-only 本机控制载体：分发、命令参考、五级寻址链、登记表与集中根位置、本机通道、生命周期与重启、握手与已知限制
tags:
  - 模块
  - CLI
  - Bun
  - TypeScript
  - CLI-only
  - IPC
timestamp: "2026-11-30T18:18:34+08:00"
resource:
  - cli/
  - package.json
  - bun.lock
---

# CLI 载体（`cli/`，命令 `gda`）

> 审计日期：2026-11-23（batch 单操作失败不中断整批、注册表读改写单锁原子、stop 端点存活二次确认、IPC 已发出不回退重发、安装校验后登记 manifest 与失败回滚；命令与测试数值以命令参考表与 [tests.md](../tests.md) 为准）

## 定位与分发

**Bun + TypeScript 源码直跑**：开发期无构建步骤、零运行时依赖；发布期可选 `bun build --compile` 独立二进制（内嵌 Bun 运行时，见下表第三行）。`package.json` 的 `bin` 将 `gda` 映射到 [`cli/bin/gda.ts`](../../../cli/bin/gda.ts)（shebang `#!/usr/bin/env bun`，4 行转发到 `src/main.ts`）。`devDependencies` 仅 `typescript ^5.6.0` 与 `@types/bun latest`（仅类型检查），`bun.lock` 只含二者传递闭包，**无任何运行时依赖**。

三条分发路径，同属阶梯第二级「GDA CLI」：

| 路径 | 命令 | 用途 |
|---|---|---|
| bunx（技能书默认，钉版本） | `bunx "github:jesspig/Godot-Autopilot#<VERSION>" <cmd>` | 阶梯第二级的 bunx 分发；`<VERSION>` 取根 `VERSION`（当前开发版 `0.3.7-dev`；README 使用动态 release badge、不写版本钉），由 `version_sync_guard` 兜底与全部版本钉同值 |
| bun install -g（人类文档） | `bun install -g github:jesspig/Godot-Autopilot#<VERSION>` | 全局安装后直接用 `gda <cmd>` |
| 独立二进制（无需任何 JS 运行时） | 从 GitHub Release 下载 `gda-<version>-<platform>.zip`（Windows）或 `.tar.gz`（其余），对照 `sha256sums.txt` 校验后直接运行 | 阶梯第二级的独立二进制分发；目标五个：`windows-x64` / `linux-x64` / `linux-x64-musl` / `macos-arm64` / `macos-x64`；macOS 产物为 ad-hoc 签名（非公证）；下载器对 `v<version>` 与 `<version>` 两种 tag 依次尝试 |

**不进 addon 包**：CLI 独立于 GDExtension 插件（`godot-autopilot.dll` 等），不参与 `gda-dev-tools build`/`deploy`/`package`，不进 `addons.zip`；独立二进制作为**单独的 release 资产**与 `addons.zip` 并列发布（`release.yml` 的 `cli` 作业，5 个目标；`ci.yml` 的 `cli-bins` 作业做三平台冒烟）。发布资产含 `addons.zip`、5 个平台的 `gda-<version>-<platform>` 归档与 `sha256sums.txt`；0.3.3 起 `sha256sums.txt` 同时覆盖 `addons.zip`，`gda install plugin` 下载后校验插件包，0.3.2 及更早的插件包需手动解压。

**独立二进制安装脚本**（`scripts/install.ps1` / `scripts/install.sh`）：下载归档后先对照 `sha256sums.txt` 校验，**校验通过才**写自更新 manifest（`~/.godot-autopilot/cache/manifests/cli-<version>.json`，含 sha256/size/platform/fetched_at；跳过校验时不登记）。替换二进制采用「备份旧版本 → 写入临时文件 → 移动到目标」，新版本落位失败即恢复旧版本并报错退出。`gda install plugin` 同样把停止运行中编辑器实例推迟到归档内容校验通过之后。

**输出语言**：CLI 面向国际用户，全部用户可见文本（帮助、错误消息、suggestion、退出码说明）均为英文；源码内注释不受此约束。

## 缓存与更新

| 项 | 事实 |
|---|---|
| bunx 缓存位置 | `%TEMP%\bunx-*`（Windows） |
| `--no-install` 未缓存 | 0.07s 快失败（不命中缓存即报错退出） |
| 冷下载耗时 | 实测 76–242s（网络相关，首次 `bunx github:...` 需下载仓库 tarball） |
| PowerShell 引号 | 含 `#` 的 ref 必须加引号（`#` 在 PowerShell 起始注释），故技能书统一写 `bunx "github:jesspig/Godot-Autopilot#<VERSION>"` |
| 更新方式 | 钉版本天然隔离；同版本清 `%TEMP%\bunx-*` 后重新下载 |

## 命令参考

命令面唯一事实源是 `gda --help`、`gda commands --json` 与 [`cli/assets/command-manifest.json`](../../../cli/assets/command-manifest.json)（三者同源，由 `cli/src/command-spec.ts` 生成）。`gda --help` 列 **38 个顶层入口**（含别名与 CLI 原生命令），注册表共 **20 组 / 112 条**（`GROUP_RUNNERS` + `COMMAND_SPECS` 的可达集合）。下表先逐条列出 help 顶层入口，再按 manifest 的 20 组列出全部 112 条；组内省略的别名一律以 `gda --help` 与 manifest 为准。

### help 顶层入口（40 条，逐条对齐 `gda --help`）

| 顶层入口 | 注册路径 / 来源 | 用途 |
|---|---|---|
| `ping` | `editor.ping` | Check native control-plane connectivity |
| `status` | `editor.status` | Show instance status and project info |
| `categories` | `tool.categories` | List tool categories |
| `search <query>` | `tool.search` | Search tools |
| `describe <tool>` | `tool.describe` | Show one tool's schema and side effects |
| `call <tool>` | `tool.call` | Call a tool |
| `batch --args-file <path>` | CLI 原生入口（`COMMANDS.batch`；不在 manifest 112 条内） | Run multiple tool calls over one native IPC session（`-` 读 stdin）；单条失败只记入该条结果，不中断整批 |
| `list` | `editor.list` | List running Godot instances（`--probe-port` 追加指定端口探测） |
| `docs sync` | `docs.sync` | Export engine docs into the local cache（always） |
| `docs status` | `docs.status` | Show the resolved engine, project pin, and cache state |
| `docs search <query>` | `docs.search` | Search classes, members, and global utilities |
| `docs class <name>` | `docs.class` | Show one class（`--section`/`--member`/`--full`） |
| `docs member <class> <name>` | `docs.member` | Show one member by name（`--kind`） |
| `docs clear` | `docs.clear` | Remove cached docs（`--engine <x.y>` 或 `--all-buckets --force-clear`） |
| `skills list` | `skills.list` | List the bundled skill books（offline） |
| `skills show <name>` | `skills.show` | Print one skill book's SKILL.md；`--skill-file <rel>` 读辅助文件 |
| `tools list` | `tool.list` | List canonical tools from a live instance（`--category`/`--tag`） |
| `projects` | `project.list` | List known Godot projects（offline） |
| `start` | `editor.start` | Start a Godot editor |
| `stop` | `editor.stop` | Stop a Godot editor（`<id>` / `--id` / `--port` / `--project`） |
| `restart` | `editor.restart` | Restart a Godot editor with the same port and settings |
| `logs` | `logs.show` | Show an instance log |
| `cache list` | `cache.list` | List cache manifests |
| `cache info` | `cache.info` | Show cache root, entry count, and size |
| `cache clear` | `cache.clear` | Remove old cache entries（requires `--force-clear`） |
| `trace list` | `trace.list` | List recent trace events（plugin + CLI） |
| `trace show <id>` | `trace.show` | Show all events with one trace id |
| `trace summary` | `trace.summary` | Summarize latency, failures, retries, and top tools |
| `trace slow` | `trace.slow` | List calls slower than `--slow <ms>`（default 1000） |
| `trace failures` | `trace.failures` | List failed tool calls |
| `trace export` | `trace.export` | Export traces as jsonl or otlp（`--export-format`） |
| `monitor status` | `monitor.status` | Show game monitor scope and recording directory |
| `monitor sessions` | `monitor.sessions` | List recorded game monitor sessions |
| `monitor report <id>` | `monitor.report` | Analyze one session（或 `--input-file <path>` 离线 JSONL） |
| `monitor export <id>` | `monitor.export` | Copy one session JSONL into GDA home |
| `install skills` | `install.skills` | Install skill books to `~/.agents/skills`（`--prune` 清理退役目录） |
| `install plugin` | `install.plugin` | Install the Godot addon into a project |
| `update <target>` | `update.run` | Update cli, skills, plugin, or all（`--check` 只查状态） |

下面 20 组 / 112 条为 `gda commands --json` 与 manifest 的完整命令面；`gda <group> <sub>` 均可直接执行，help 中列出的顶层名是其中一部分的别名（完整别名表见 manifest `aliases`）。旧的一级命令 `prompts` / `resources` / `tasks` 与 `tool batch`、`resource prompts` 已在 T-11 收缩中下线，仅保留这里的单一工具调用入口；历史背景见 [../release-notes/0.3.6.md](../../release-notes/0.3.6.md)。

| 组（条数） | 子命令（`gda <group> <sub>`） | 用途 |
|---|---|---|
| editor（6） | `list` / `ping` / `restart` / `start` / `status` / `stop` | 实例枚举、探活、状态、启停与重启；`--force-stop` 才强杀 |
| project（3） | `info` / `list` / `open` | 工程元数据、已知工程枚举与在编辑器中打开 |
| tool（6） | `call` / `categories` / `describe` / `list` / `ping` / `search` | 工具发现、详情与统一调用（`--confirm` 确认高风险） |
| docs（6） | `class` / `clear` / `member` / `search` / `status` / `sync` | 离线引擎文档缓存与查询；`clear` 用 `--all-buckets --force-clear` |
| debug（10） | `attach` / `errors` / `eval` / `inspect` / `output` / `report` / `repro` / `stack` / `status` / `trace` | 活动实例检查、错误/堆栈/输出、报告与复现编排 |
| logs（6） | `cli` / `editor` / `game` / `list` / `plugin` / `show` | CLI/编辑器/游戏/插件日志流与实例日志 |
| scene（10） | `add` / `diff` / `list` / `node` / `open` / `property` / `save` / `signal` / `tree` / `verify` | 场景打开、节点与属性编辑、保存/校验和信号连接 |
| script（10） | `attach` / `compile` / `create` / `delete` / `exec` / `list` / `patch` / `read` / `reload` / `test` | 脚本读写、编译检查、补丁、重载与内联测试 |
| resource（12） | `get` / `import` / `inspect` / `list` / `move` / `read` / `references` / `rename` / `save` / `set` / `templates` / `watch` | 工程资源查询、读写、重命名/移动、引用与模板；无 `prompts` |
| game（8） | `capture` / `eval` / `input` / `play` / `scenario` / `start` / `status` / `stop` | 游戏运行生命周期、画面捕获、输入/脚本/场景时间线 |
| test（6） | `list` / `run` / `scenario` / `script` / `status` / `watch` | 测试套件枚举、运行、内联脚本用例与状态跟踪 |
| job（7） | `cancel` / `clean` / `get` / `list` / `logs` / `status` / `wait` | 异步任务的枚举、查询、事件、取消、清理与等待 |
| trace（6） | `export` / `failures` / `list` / `show` / `slow` / `summary` | Trace v4 查询、慢调用/失败过滤与导出 |
| monitor（4） | `export` / `report` / `sessions` / `status` | 游戏监视会话枚举、报告分析与导出 |
| cache（3） | `clear` / `info` / `list` | 本地缓存清单/大小/清理；`clear` 需 `--force-clear` |
| update（2） | `check` / `run` | 更新检查与执行（cli/skills/plugin/all） |
| doctor（2） | `diagnose` / `run` | 实例诊断与环境检查 |
| shell（1） | `run` | Shell 级执行（`--protocol`/`--timeout`；高危，禁止拼接外部输入） |
| skills（2） | `list` / `show` | 内置技能书枚举与打印 |
| install（2） | `plugin` / `skills` | 安装 Godot 插件与技能书 |

组/条数合计 **20 / 112**，与 `gda commands --json` 的 `group_count`/`command_count` 及 manifest 一致；`gda --help` 中不在这 112 条内的唯一入口是原生 `batch`（见上表标注）。每条命令的必填位置参数、命令行 flag、风险级别与调用示例以 manifest 的同名字段（`positional`/`flags`/`risk`/`examples`/`invoke`）为准。

### 全局选项（与 `gda --help` 逐条一致；定义见 [`src/args.ts`](../../../cli/src/args.ts)）

| 选项 | 类型 | 适用 | 说明 |
|---|---|---|---|
| `--port <text>` | 字符串 | 连接命令 | Target connection port（never a listen port），1–65535；`start` 不接受 |
| `--id <text>` | 字符串 | 连接命令/stop/restart | Target instance id from the registry |
| `--project <text>` | 字符串 | 连接命令/start/stop/restart | Project directory |
| `--socket <path>` | 字符串 | 连接命令 | Connect through the plugin's local IPC socket |
| `--format <json>` | 字符串 | 输出 | Machine output format |
| `--json` | 布尔 | 输出 | Alias for `--format json`（兼容性别名） |
| `--pretty` | 布尔 | 输出 | Pretty-print JSON output（2-space indent） |
| `--raw` | 布尔 | 输出 | Raw business payload inside the envelope（图片 data 脱敏为 `<redacted N bytes>`） |
| `--timeout <text>` | 字符串 | 连接命令 | Call timeout in seconds |
| `--category <text>` | 字符串 | tool list/search | Filter by category |
| `--tags <text>` | 字符串 | tool list/search | Filter by tags（逗号分隔） |
| `--tag <text>` | 字符串 | tool list/search | Repeatable tag filter |
| `--include <text>` | 字符串 | 查询 | Repeatable include filter |
| `--artifact <name>` | 字符串 | cache | Cache artifact: `cli` / `plugin` / `skills` |
| `--path <dir>` | 字符串 | install skills | Install target directory |
| `--source <mode>` | 字符串 | install/update | `auto`（默认）/ `online` / `cache` / `builtin` |
| `--offline` | 布尔 | install/skills | Never touch the network；use cache, then builtin |
| `--with-csharp-runtime` | 布尔 | install | 安装时在 C# 工程加 `GdaCSharpRuntime` autoload |
| `--args <json>` | 字符串 | tool.call / call | Tool arguments as a JSON string |
| `--args-file <path>` | 字符串 | tool.call / call / 多条命令 | Tool arguments from a JSON file（`-` 读 stdin） |
| `--save-images <dir>` | 字符串 | 连接命令 | Write returned images to a local directory |
| `--save <dir>` | 字符串 | game.capture 等 | Write blobs to a directory |
| `--godot <path>` | 字符串 | start | Explicit Godot executable |
| `--headless` | 布尔 | start | Start the editor headless |
| `--play` | 布尔 | start | Play the current scene once ready |
| `--no-import` | 布尔 | start/restart | Skip the asset import pre-step |
| `--wait <sec>` | 字符串 | start/stop/restart | Readiness/stop wait in seconds，0 = do not wait |
| `--force-stop` | 布尔 | stop/restart | Force-stop the process |
| `--force-clear` | 布尔 | docs clear / cache clear | Confirm an explicit clear |
| `--force-install` | 布尔 | install/update | Overwrite existing managed files |
| `--all-projects` | 布尔 | list/editor.list | Include projects with no running instance |
| `--all-buckets` | 布尔 | docs clear | Remove every docs cache bucket |
| `--probe-level <level>` | 字符串 | start | Liveness level `light`（默认，TCP）/ `strict`（HTTP 探活） |
| `--probe-port <port>` | 字符串 | list | Probe a specific port（不扫描） |
| `--report-file <path>` | 字符串 | debug.report | Write a debug report |
| `--skill-file <rel>` | 字符串 | skills.show | Read an auxiliary skill file |
| `--input-file <path>` | 字符串 | monitor.report | Read offline monitor JSONL |
| `--export-format <fmt>` | 字符串 | trace.export | Trace export format `jsonl` / `otlp` |
| `--projects` | 布尔 | list | Aggregate entries by project instead of per instance |
| `--stale` | 布尔 | list | Keep only non-live entries |
| `--progress` | 布尔 | call | Print progress diagnostics to stderr |
| `--docs-file <path>` | 字符串 | docs 查询 | Read an external `extension_api.json`（绕缓存与导出；由 docs 子命令解析，不在 help 全局段） |
| `--tail <n>` | 字符串 | logs | 日志末尾行数（默认 50） |
| `--section <name>` | 字符串 | docs class | `brief`/`description`/`methods`/`properties`/`signals`/`enums`/`constants`/`operators`/`constructors`/`all` |
| `--member <text>` | 字符串 | docs class | Filter members by name or signature |
| `--kind <kind>` | 字符串 | docs search/member | `class`/`method`/`property`/`signal`/`enum`/`constant`/`utility` |
| `--class <name>` | 字符串 | docs search | Restrict results to one class |
| `--engine <x.y>` | 字符串 | docs clear | Remove one cache bucket（stable 用 `x.y`，预发布用 `x.y-status`） |
| `--full` | 布尔 | docs class | Include every section |
| `--prune` | 布尔 | install skills | Remove retired skill directories |
| `--confirm` | 布尔 | tool.call / 高风险命令 | Approve the shown tool/target/risk/argument summary |
| `--help` / `--version` | 布尔 | — | Show this help / Show the version |

`--quiet`、旧 `--force`、`--all`、`--file`、`--probe`、`--input`、`--transport`、`--no-fallback` 均不在 `gda --help` 中；legacy 名按 manifest `flag_migrations` 迁移到上表的新名（`--force` → `--force-stop`/`--force-clear`/`--force-install`，`--all` → `--all-projects`/`--all-buckets`，`--file` → `--report-file`/`--skill-file`/`--input-file`，`--probe` → `--probe-level`/`--probe-port`，`--input` → `--confirm`）。传入已迁移的旧名报用法错误（退出码 3）。

选项支持 `--opt=value` 与 `--opt value` 两种形式；`--` 之后全为位置参数。`--id`/`--port`/`--project` 互斥（同时指定报 `use only one of --id/--port/--project`）。
### 退出码（[`src/errors.ts`](../../../cli/src/errors.ts)）

与 `gda --help`、`cli/src/errors.ts` 的 `ExitCode` 及 manifest 的 `exit_codes` 一致，共七态；`可重试` 列只给出通用策略，业务载荷的 `retryable` 字段优先。

| 码 | 名称 | 语义（与 help 文案一致） | 可重试性 |
|---|---|---|---|
| 0 | `Success` | success | 否（已成功） |
| 1 | `ToolFailure` | tool or business failure（业务载荷含 `error`，读载荷不读传输层） | 条件重试：仅当载荷带 `retryable=true`；否则先读状态确认副作用是否落地 |
| 2 | `Transport` | transport or environment failure（连接拒绝、超时、HTTP 非 2xx、引擎缺失、文档导出失败） | 是（传输侧可重试；但 IPC 请求已写出时结果未知，**不得重发**） |
| 3 | `Usage` | usage error（未知命令、缺参、非法选项） | 否（须修正用法） |
| 4 | `ConfirmationRequired` | confirmation required (nothing was sent) | 否（须显式加 `--confirm` 后重新调用） |
| 5 | `UserDeclined` | user declined confirmation | 否（用户已拒绝，操作未执行） |
| 130 | `Interrupted` | interrupted（SIGINT） | 否（先确认中断前是否已产生副作用，不盲目重发） |

### 输出契约（[`src/output.ts`](../../../cli/src/output.ts) + [`src/payload.ts`](../../../cli/src/payload.ts)）

- **stdout 仅载荷**：默认紧凑 JSON（`JSON.stringify` 无缩进），`--pretty` 缩进 2 空格；`--raw` 输出原始信封（`result.content` 中 image 的 `data` 替换为 `<redacted N bytes>`）。
- **诊断走 stderr**：`[gda]` 前缀（错误消息、suggestion、工具失败提示）。
- **载荷提取**：从 `result.content` 提取 text（`JSON.parse`）与 image（base64 字节数）；`--save-images DIR` 落盘 `gda_<stamp>_<n>.png`；`toolFailed` 由 `result.isError` 或内层 `error` 字段判定。
- **请求体上限**：4 MiB（`MAX_BODY_BYTES`），超限报传输错误。

### 离线与资产命令（2026-11-13 更新）

- 离线族（无运行实例也可用）：`gda skills list` 与 `gda skills show <name> [--skill-file <rel>]` 列出/打印 1 张入口技能卡与 23 篇 references；`gda projects` 按 `<集中根>/projects/*` 聚合工程（名/路径/hash/实例数/最后活动/存活）。
- 工具发现（live）：`gda tools list`（注册路径 `tool.list`，`--category`/`--tag`/`--tags`）输出 `{tools, total}`；`gda search [query]`（`tool.search`）无 query 输出 `{categories}`、有 query 输出 `{results}`（服务端默认 20 条）。统一调用入口为 `gda call <tool>`（`tool.call`，支持 `--args`/`--args-file`/`--confirm`）；`gda tool describe <tool>` 查详情。没有 `--refresh`，旧一级 `prompts`/`resources`/`tasks` 与 `tool batch` 已下线。
- 资产安装、更新与缓存：`gda install skills [--offline] [--path <dir>] [--prune]` 安装 1 张入口卡 + 23 篇 references；`gda install plugin [--with-csharp-runtime]` 把插件装进工程；`gda update <cli|skills|plugin|all> [--check] [--force-install]`（`update.check` 为独立子命令）；`gda cache list|info|clear`（`clear` 需 `--force-clear`，`--artifact` 过滤 cli/plugin/skills；`cli` 资产按当前平台键筛选）。归档解压后做 zip-slip 防护：逐项以 realpath 校验是否越界，越界即报传输错误。
- `gda list`（`editor.list`）支持 `--all-projects`（含未运行工程）、`--projects`（按工程聚合）、`--stale`（仅非存活）、`--probe-port <port>`（探测指定端口，不扫描）；条目 `live` 保留布尔并新增 `liveDetail {pid, endpoint}` 两级。
- IPC 通道（2026-11-13 T-03）：`--socket <path>` 或实例索引的 `endpoints.ipc` 使 `gda call` 直连插件本机通道；帧为 4 字节大端长度前缀 + JSON（单帧 4 MiB），首帧 `initialize` 必须在 `params._meta.gda_token` 带令牌；Windows 走 loopback TCP，POSIX 走 AF_UNIX。连接失败仅在请求尚未写出时回退端口通道。**请求一旦写出即不因丢响应而重发**：超时或连接中断时若请求已发出，按传输错误退出码 2 并提示「the execution result is unknown and the call was not retried」，避免重复副作用；IPC 返回令牌错误（code -32001/-32002）时不回退到无鉴权的 HTTP。实现见 [`src/ipc/client.ts`](../../../cli/src/ipc/client.ts) 与 [`src/rpc/client.ts`](../../../cli/src/rpc/client.ts)。

## 离线引擎文档（`gda docs`）

数据源与缓存：

- 后端为 `godot --headless --dump-extension-api-with-docs`，产物含官方 docstring，不联网；缓存为 `<gdaRoot>/docs/<key>/extension_api.json` 与 `meta.json`。`key` 对 stable 为 `x.y`、预发布为 `x.y-<status>`（如 `4.8-dev`、`4.8-rc1`），同一 minor 的 patch 共用一桶。
- 解析顺序：`--godot` ＞ live 实例的 `godot` 二进制 ＞ `project.godot` 的 `config/features` ＞ 最新缓存 ＞ PATH；新鲜度按完整版本 `x.y.z` + status 比对，只有项目 pin 时按 `x.y` 复用（`verified=false`）。缓存缺失或不一致时自动导出一次。
- 导出失败（无二进制、构建无文档、超时）退出码 2，不回退旧缓存；`--docs-file <path>` 绕过缓存与导出。

命令行为：

- `sync` 总是导出，`status` 只读，`search`/`class`/`member` 查询前执行 `ensureDocs()`，`clear` 按桶清理。
- `search` 默认 20 条、上限 200；`class` 默认只给 brief/description/counts，`--section`/`--member`/`--full` 展开；`member` 自动判定 method/property/signal/enum/constant/utility。
- 查询输出单个 JSON：`engine{key,resolved,generated_by,source,verified}`、`cache{status,path,synced_at,generated_by,verified}`、`results|class|matches` 与 `total`；`cache.status` 为 `fresh`/`auto-exported`/`external`，`engine.source` 为 `explicit`/`live`/`project`/`newest-cache`/`path`。

## 寻址链（[`src/target.ts`](../../../cli/src/target.ts)）

`--id`/`--port`/`--project` 互斥（同时指定报 `use only one of --id/--port/--project`）。解析为**五级优先链**，每一级记录来源（`source`）与链位（`chain`）：

| 优先级 | 链位 `chain` | 来源 | `source` | 行为 |
|---|---|---|---|---|
| 1 | `port` | `--port` | `cli` | 直接端口（1–65535，非法报用法错误） |
| 2 | `id` | `--id` | `id` | CLI 本地注册表按实例 ID 查找，**须进程存活**，否则报 `unknown instance` |
| 3 | `env` | `GODOT_AUTOPILOT_PORT` 环境变量 | `env` | 环境变量端口 |
| 4 | `plugin-index` | 插件全局实例索引 | `project` / `cwd` | 读 `<集中根>/instances.json`，按工程路径匹配（**不要求进程存活**） |
| 5 | `cli-registry` | CLI 本地注册表 | `project` / `cwd` | 按工程路径（`--project` 或当前工作目录）找**存活**实例 |

无显式选项时的环境链为 **env → 插件全局索引 → CLI 本地注册表**；均未命中时报 `no running Godot Autopilot instance for <path>`，不再有默认端口回退。

**错误回溯**：连接失败时错误信息携带命中的端口、`source` 与 `chain`，便于判断是哪一级解析出的目标。

**存活校验两级**（[`src/probe.ts`](../../../cli/src/probe.ts)）：轻量（默认）只做 TCP 连接探测（800ms 超时），能连上即视为存活；严格级在轻量之上再对端点 URL 发一次 HTTP GET，能应答才算存活，可识别「端口被非 HTTP 服务占用」的假阳性。

## 集中根与两套注册表

**集中根解析**（[`src/platform.ts`](../../../cli/src/platform.ts) `gdaHome()` / `gdaRoot()`）：`GODOT_AUTOPILOT_HOME` 显式覆写 > `os.homedir()`，其下固定目录名 `.godot-autopilot`（`GDA_HOME_DIR_NAME`），CLI 侧只有这两级。插件侧为四级（另含平台环境变量与派生兜底，候选必须是已存在目录），差异见 [端口与实例登记](ports.md)「已知限制」。

| 注册表 | 位置 | 记录者 | 用途 |
|---|---|---|---|
| CLI 本地注册表 | `<集中根>/cli/instances.json`（state dir 可由 `GODOT_AUTOPILOT_CLI_HOME` 覆写） | `gda start` | CLI 自己拉起的编辑器实例 |
| 插件全局实例索引 | `<集中根>/instances.json` | 插件（编辑器进程内） | 所有在跑的插件实例，含端口、进程号与 IPC 端点 |

插件全局索引是 CLI 发现插件实例的权威来源；不保存 REST 令牌（REST 面已于 0.3.2 移除），实例鉴权走 IPC 端点自带的 `gda_token`。

## 登记表（[`src/registry.ts`](../../../cli/src/registry.ts)）

**state dir 解析**：`GODOT_AUTOPILOT_CLI_HOME` 显式覆写 > `<集中根>/cli/`（即 `gdaRoot()` 下固定目录名 `cli`）。无法确定时报错并提示设 `GODOT_AUTOPILOT_CLI_HOME`。

**`instances.json` schema**：

```json
{
  "version": 1,
  "instances": [
    {
      "id": "p<pid>",
      "project": "绝对路径",
      "port": 9530,
      "pid": 12345,
      "startedAt": "ISO8601",
      "headless": true,
      "godot": "Godot 可执行文件绝对路径",
      "log": "state dir logs/<id>.log 绝对路径"
    }
  ]
}
```

**锁与死 pid 清理**：

- 锁文件 `instances.lock`，`wx` 排他创建；50ms 重试间隔、2000ms 总超时。
- 死锁窃取：mtime 超 10s 且锁内 pid 不存活时删除锁继续。
- 原子写：tmp 文件（`instances.json.<pid>.tmp`）+ `rename`。
- 读改写原子化（`withRegistryLock`）：`start` 登记、`stop` 移除等改动把「加载 → 修改 → 原子写」纳入同一把锁内执行，避免并发实例登记互相覆盖。
- 加载时过滤死 pid 条目（`isAlive` 探测），有清理则写回。`isAlive` 在 Windows 上解析 `tasklist /FI "PID eq N" /NH /FO CSV` 输出的 pid 字段，**与系统语言无关**；POSIX 走 `process.kill(pid, 0)`。

## 生命周期语义

### start（[`src/commands/start.ts`](../../../cli/src/commands/start.ts) + [`src/process.ts`](../../../cli/src/process.ts)）

1. **同工程活跃实例预检**（[`src/preflight.ts`](../../../cli/src/preflight.ts)）：**启动编辑器之前**判断工程是否已有活跃实例，命中即**拒绝启动**（退出码 2），消息给出已有实例端口与进程号，suggestion 给出 `gda stop --project <工程>`、`--port <端口>` 或 `GODOT_AUTOPILOT_ALLOW_MULTI_INSTANCE=1` 三条路径。
   - **活跃判定**（任一命中）：① CLI 本地注册表按工程路径找**进程存活**条目（`findLiveByProject`）；② 插件全局索引（`<集中根>/instances.json`）中**工程路径相同**且**进程存活**的记录，再用两级存活校验确认端口在应答（`--probe-level` 级别，默认轻量 TCP，严格级加 HTTP GET）。陈旧登记不触发拒绝。
   - **显式 `--port` 按用户意图处理**：用户要另起实例，故**不拒绝**，改为在 stderr 提示冲突（已有实例的端口与进程号 +「同一个工程开第二个编辑器可能静默崩溃」）；端口相同则点明已被占用。
   - **豁免开关**：`GODOT_AUTOPILOT_ALLOW_MULTI_INSTANCE`（与插件侧同名同语义，空串与 `0`/`false`/`off`/`no` 视为关闭）开启时跳过拒绝并改为告警。
   - 提示只含端口与进程号，**不含令牌等敏感信息**。
2. **Godot 可执行文件链**：`--godot` > PATH 搜索（Windows: `godot.exe`/`godot4.exe`；其他: `godot`/`godot4`）。**不读 `GODOT_PATH`，也不读 `<project>/.env`**——前者历史上仅服务 L2 引擎测试（2026-11 删除），生产环境无需嗅探；未指定且 PATH 未命中即报错并提示 `--godot`。
3. **端口**：由插件在启动时分配并持久化（首次在 20000–29999 随机，重启复用；显式 `GODOT_AUTOPILOT_PORT` 可覆盖）；`gda start` 不再选择或注入端口，传 `--port` 会报用法错误，就绪后从插件实例索引读取实际端口。
4. **导入预步**：默认执行 `--headless --import --path`（120s 超时，失败非致命仅告警）；`--no-import` 跳过。
5. **启动与脱父**：直连 `spawn` 拉起编辑器（stdin 忽略、stdout/stderr 重定向日志，注入 `GODOT_AUTOPILOT_PORT`）。Windows 置 `detached: true` 脱离父进程与控制台（避免 Bun 直系子进程随 CLI 退出被作业对象连带杀掉），再 `unref()`；**pid 由 `spawn` 直接返回**，不做端口反查。非 Windows 不设 `detached`。引擎不可执行时抛 `failed to launch the editor executable: ENOENT: …`，suggestion 为 `check the --godot path points at a runnable Godot binary`；此时编辑器未启动，不进回滚，pending 日志直接删除。
6. **就绪探测**：TCP + `gda ping`（`direct: true`，500ms 间隔，默认 60s，`--wait` 覆盖，0=不等待）；提前退出或超时均报传输错误并附日志路径。**失败回滚**（`rollbackFailedStart`）：终止编辑器并删除 pending 日志，不写登记表；终止三态均带 pid——`the editor process (pid N) was terminated` / `the editor process (pid N) had already exited` / `the editor process (pid N) could not be terminated, stop it manually: taskkill /F /T /PID N`（POSIX 为 `kill -9 N`）；日志处置附消息尾（`its pending log was removed` / `its pending log could not be removed (…)`）。
7. **登记**：就绪后经 `withRegistryLock` 原子写入 registry（id = `p<pid>`），日志从 `.pending-<port>-<ts>.log` 重命名为 `<id>.log`。
8. **`--play`**：就绪后调 `play_editor_current_scene`（非致命，失败仅告警）。

### stop（[`src/commands/stop.ts`](../../../cli/src/commands/stop.ts)）

- **停止方法按窗口状态选择**（`stopMethod(force, headless)`）：显式 `--force-stop` **或目标实例 `headless: true`** 时强制停止，否则优雅停止。无窗口实例收不到不带 `/F` 的 `taskkill` 关闭请求，故必须直接强制；此时输出的 `method: "force"` 是**预期值**，不是优雅停止超时后的降级。
- **停止前端点存活二次确认**：以实例登记端口（优先 `instancePort`）取 `cachedEndpointAlive` 的 TTL 探测结果；端点端口存在且探测为不存活（身份不符）时，仍按 pid 停止但向 stderr 告警 `endpoint on port <port> did not confirm identity; falling back to pid-based stop`。无缓存或已过期（返回 `null`）时静默按 pid 停止。
- **有窗口实例默认优雅**（Windows `taskkill /PID`，其他 `SIGTERM`，默认等 10s，`--wait` 覆盖）；**失败只报告**：超时未退出输出 `ok: false` + hint（`the process is still running; retry with --force`；CLI 接收的 flag 实际为 `--force-stop`），退出码 2 并**保留登记**，不会静默升级为强制停止。
- **`--force-stop` 强杀**：Windows `taskkill /F /T /PID`，其他 `SIGKILL`；仍存活报 `the process survived a force stop`。停止成功后经 `withRegistryLock` 从 registry 移除条目。
- **失败诊断识别任务存储中毒（11-18 新增）**：优雅停止失败时经 `collectTaskStorePoisoning`（[`src/commands/stop-diagnosis.ts`](../../../cli/src/commands/stop-diagnosis.ts)）读该工程最新 `gda-*.log` 尾部 64 KiB，命中签名 `task store: failed to persist` 即在 hint 输出中毒诊断（SDK FileTaskStore compaction bug on Windows，非瞬时磁盘错误）+ `retry with --force (this discards unsaved scene edits)` 风险提示；未命中保持原 hint。退出码不变，仅增诊断文本。

### restart（[`src/commands/restart.ts`](../../../cli/src/commands/restart.ts)）

- **定位规则与 `stop` 一致**：位置参数 `<id>`，或 `--id` / `--port` / `--project` 三选一（同时给出报用法错误）。只作用于 **CLI 本地注册表**的实例（`source="cli"`）；插件索引中不由 CLI 拉起的编辑器（`source="plugin"`）只用于展示与寻址，不能 `stop`/`restart`。
- **流程**：定位条目 → 进程存活时按 `stop` 规则停止（**无窗口或显式 `--force-stop` 强制**；有窗口优雅：Windows `taskkill /PID`、其他 `SIGTERM`）→ 等待 `--wait` 秒（默认 10 秒）→ 从注册表移除旧条目 → 以**原工程、原 headless、原 godot 路径**调用 `start`（不显式传端口，端口由插件分配；`--wait` 在此阶段生效，默认 60 秒就绪超时；`--no-import` / `--play` / `--probe-level` 随本次调用传入）→ 输出 `{ok: true, restarted: true, previous: {id, pid, port}, ...新实例视图}`。
- **端口可能变化**：实例端口由插件持有，重启不保证复用原端口；新端口与原端口不同时，回包额外附 `note: restarted on port <新端口>; the instance port is owned by the plugin, so it may differ from the previous port <原端口>`。
- **失败语义**：优雅停止等待超时仍未退出 → **不启动替代实例**，退出码 2，建议改用 `--force-stop` 或手工停止，并保留登记（同一工程同时开两个编辑器可能静默崩溃，见 [端口与实例登记](ports.md)「同一工程的多实例：默认拒绝」）。suggestion 同样经 `gracefulRestartSuggestion(poisoned)` 识别任务存储中毒签名并附 `--force-stop` 风险提示（11-18 新增，诊断源与 stop 相同）。启动阶段失败时，错误消息追加「原实例已被停止」。
- 目标实例本就已退出时，跳过停止与等待，直接按登记的工程 / headless / godot 路径重新拉起（端口仍由插件分配）。

### logs / list

- `logs <id>`：读 state dir `logs/<id>.log`，输出末尾 `--tail` 行（默认 50）。
- `list`：输出**合并后的实例数组**，每项 `{id, source, project, port, pid, headless, startedAt, live}`（`source=probe` 时 `pid` 为空）——
  1. **CLI 本地注册表**条目（`source="cli"`）原样输出，`live` 由 `isAlive(pid)` 实时判定；
  2. **插件全局实例索引**（`<集中根>/instances.json`）中 `pid`/`port` 非空、进程存活且未被 CLI 条目按 `pid`/`port` 占用的记录（`source="plugin"`，`id=instance_id`，`project=projectPath`，`startedAt` 由 epoch ms 转 ISO，`live=true`），按 `startedAt` 倒序；
  3. `--probe-port <port>` 指定的端口经轻量 TCP 探针可达时追加 `{id: "probe:<port>", source: "probe", project: "", pid: null, live: true}`；只探测该端口，**不做端口扫描**。
- 空列表时：带 `--probe-port` 输出「probed port 无存活实例」提示；未带时输出「没有 CLI 启动或插件索引的实例，可加 `--probe-port <port>` 探测特定端口（不扫描）」，均以退出码 0 结束。

## 控制面（已移除）

0.3.2 起移除 `gda serve`、`gda api`、`gda endpoints` 与插件 REST `/api`、API token。CLI 现在只通过本机通道连接插件；历史控制面口径仅保留在 [changelog](../changelog/2026-10-23-log.md)。

## 本机连接协议（[`src/rpc/client.ts`](../../../cli/src/rpc/client.ts)）

**标准握手**：`initialize`（protocolVersion `2025-11-25`，clientInfo `gda-cli`）→ `notifications/initialized` → 工具调用。首次调用遇 400 + `-32600`（未初始化）时自动补握手并重试一次；握手状态按目标键控，切换目标各自握手。

**协议版本对齐（2026-10-19）**：声明版本取 SDK 旧世代当前版本 `kLegacyProtocolVersion = "2025-11-25"`——GDA 未配置 `ServerOptions::protocol_version`，客户端声明受支持的旧版时服务端原样尊重（封顶 `2025-11-25`；modern `2026-07-28` 仅 `server/discover` 路径可达）。握手成功后从 initialize 响应 `result.protocolVersion` 学习协商版本，同一目标的后续 POST 携带协议版本头；学习值为 modern 或不在已知五版本表（2024-11-05 / 2025-03-26 / 2025-06-18 / 2025-11-25 / 2026-07-28）内时不发头——modern 头会触发 stateless 传输 hold-open 长连接，与单响应客户端不兼容；握手失败不留下学习值。

**直连工具集**（`META_DIRECT_TOOLS`）：探活、搜索、类别、详情、批量与脚本执行走原生 CLI 命令；其余工具经统一调用命令执行。

**响应解析**：SSE（`text/event-stream`，`data:` 帧拼接）与纯 JSON 双通道。

**SDK 0.3.7 握手升级（历史问题）**：依赖 SDK 0.3.7 起要求完整握手，旧懒握手只发 `notifications/initialized` 被拒 `-32600`；CLI 改为标准 `initialize`（`840e648`）。`cli/tests/contract.test.ts` 的 mock 服务器模拟该语义（initialize 返回 200 SSE、notifications/initialized 返回 202、未初始化 tools/call 被拒 400 + `-32600`）。

## 与技能书阶梯的关系

三级调用阶梯（[`godot-autopilot/SKILL.md`](../../../skills/godot-autopilot/SKILL.md)）：

1. **CLI 原生命令**（agent 直接执行）
2. **工具调用命令**（`gda call <tool>`，注册路径 `tool.call`，本载体；`bunx`、全局安装、独立二进制是同一载体的三种分发方式）
3. **手动兜底**（无 CLI 可用时，按 `gda --help` 与日志手工操作）

技能结构为 1 张入口卡 + 23 篇 references（CLI-first 自包含）；`gda install skills [--prune]` 安装到 `~/.agents/skills`，`--path <dir>` 可装到项目级目录（如 `<project>/.agents/skills`），`gda skills list|show` 读取内置副本。

`version_sync_guard` 扫描 `skills/` 下全部文本文件与根 `README*.md` / `INSTALL*.md`，断言其中每一处版本钉均与根 `VERSION` 同值（`VERSION` 与 `CLI_VERSION` 两个值源一并核对），非版本引用（如 `#develop`）只登记、不参与比对；覆盖范围以守卫脚本为准。

## 已知限制

- **`bun pm pack` 要求 `package.json` 有 `version`**：bunx 从 git 安装不需要该字段，故 `package.json` 未加 `version`（保持与根 `VERSION` 单一来源一致）。
- **`file:` 依赖 EPERM**：本机 `file:` 协议依赖有 EPERM 环境限制；git/tarball 路径（`github:...`）不受影响，故分发走 git 而非本地 pack。
- **集中根解析比插件简单**：CLI 两级 vs 插件四级（见上文「集中根与两套注册表」），覆写或异常 HOME 环境下两者可能分叉。**这是分工不同而非校验缺失**——CLI 无「自行推断家目录」的派生层，插件侧的存在性校验在 CLI 侧没有适用对象；判定依据见 [核心模块](core.md)「集中根解析」的两级校验口径结论。

## 测试

| 层 | 位置 | 规模 | 说明 |
|---|---|---|---|
| TS 单测 | [`cli/tests/`](../../../cli/tests/) | 47 文件；源码 `test()`/`it()` 静态声明 417 项（含 `describe.skip`/`skipIf` 块级跳过；2026-11-23 按源码统计，本轮未运行测试，实测 pass/skip 见 [tests.md](../tests.md)） | `bun test cli/tests` |
| ctest `cli_unit` | [`tests/CMakeLists.txt`](../../../tests/CMakeLists.txt) | 直接执行 `bun test cli/tests` | Bun 缺失即 configure 失败，无 SKIP 降级 |
| ctest `cli_contract` | [`cli/tests/contract.test.ts`](../../../cli/tests/contract.test.ts) | CLI 载体 mock conformance | bun 驱动 gda CLI；Bun 缺失即 configure 失败，无 SKIP 降级 |
| ctest `version_sync_guard` | [`tests/guard/version_sync_guard.ts`](../../../tests/guard/version_sync_guard.ts) | 全部版本钉与 `VERSION` 同值 | 扫描 `skills/` 全部文本文件 + 根 `README*.md` 的每一处版本钉，另含 `VERSION` 与 `CLI_VERSION` 两个值源 |

## 相关页面

- [端口与实例登记](ports.md) — 端口模型、实例登记结构与五级发现链
- [支撑模块](support.md) — 编辑器 UI、技能书与参考文件（1 张入口卡 + 23 篇）
- [安全边界与并发契约](../security_contract.md) — CLI 安全包络（§3.4）
- [测试体系](../tests.md) — ctest 注册点与 TS 单测计数
- [项目总览](../overview.md) — 目录树中的 `cli/`
