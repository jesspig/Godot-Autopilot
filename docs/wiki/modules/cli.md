---
type: 模块文档
title: CLI 载体（gda）
description: Bun + TypeScript 源码直跑的 CLI-only 本机控制载体：分发、命令参考、四级寻址链、登记表与集中根位置、GCP 原生 IPC 通道、生命周期与重启、鉴权帧与已知限制
tags:
  - 模块
  - CLI
  - Bun
  - TypeScript
  - CLI-only
  - IPC
timestamp: "2026-12-06T16:34:57+08:00"
resource:
  - cli/
  - package.json
  - bun.lock
---

# CLI 载体（`cli/`，命令 `gda`）

> 审计日期：2026-12-05（GCP 原生 IPC 鉴权帧与 9 个现役方法、四级寻址链与退役 `--port`、CLI 自有 `cli-instances.json`、插件 per-instance 登记；命令与测试数值以命令参考表与 [tests.md](../tests.md) 为准；退出码与 flag 迁移以 `gda commands --json` 运行时输出为准，退出码共六态）

## 定位与分发

**Bun + TypeScript 源码直跑**：开发期无构建步骤、零运行时依赖；发布期可选 `bun build --compile` 独立二进制（内嵌 Bun 运行时，见下表第三行）。`package.json` 的 `bin` 将 `gda` 映射到 [`cli/bin/gda.ts`](../../../cli/bin/gda.ts)（shebang `#!/usr/bin/env bun`，4 行转发到 `src/main.ts`）。`devDependencies` 仅 `typescript ^5.6.0` 与 `@types/bun latest`（仅类型检查），`bun.lock` 只含二者传递闭包，**无任何运行时依赖**。

三条分发路径，同属阶梯第二级「GDA CLI」：

| 路径 | 命令 | 用途 |
|---|---|---|
| bunx（技能书默认，钉版本） | `bunx "github:jesspig/Godot-Autopilot#<VERSION>" <cmd>` | 阶梯第二级的 bunx 分发；`<VERSION>` 取根 `VERSION`（当前开发版 `0.3.8-dev`；README 使用动态 release badge、不写版本钉），由 `version_sync_guard` 兜底与全部版本钉同值 |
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

命令面唯一事实源是 `gda --help` 与 `gda commands --json`（均由 `cli/src/command-spec.ts` 在运行时生成，无提交型 manifest 文件）。`gda --help` 的 Commands 段列 **21 个顶层入口**（20 个 legacy 别名 + CLI 原生 `batch`），Domains 段列 **20 个命令组**；注册表共 **20 组 / 112 条**（`GROUP_RUNNERS` + `COMMAND_SPECS` 的可达集合）。下表先按常用入口列出 38 条（顶层入口与子命令组合），再按 20 组列出全部 112 条；组内省略的别名一律以 `gda --help` 与 manifest 为准。

### 常用入口（38 条，逐条对齐 `gda --help` 与 `gda commands --json`）

| 入口 | 注册路径 / 来源 | 用途 |
|---|---|---|
| `ping` | `editor.ping` | Check native control-plane connectivity |
| `status` | `editor.status` | Show instance status and project info |
| `categories` | `tool.categories` | List tool categories |
| `search <query>` | `tool.search` | Search tools |
| `describe <tool>` | `tool.describe` | Show one tool's schema and side effects |
| `call <tool>` | `tool.call` | Call a tool |
| `batch --args-file <path>` | CLI 原生入口（`COMMANDS.batch`；不在 manifest 112 条内） | Run multiple tool calls over one native IPC session（`-` 读 stdin）；单条失败只记入该条结果，不中断整批 |
| `list` | `editor.list` | List running Godot instances（`--socket` 直连指定端点） |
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
| `stop` | `editor.stop` | Stop a Godot editor（`<id>` / `--id` / `--project`） |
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
| `--socket <path>` | 字符串 | 连接命令 | 直连插件 IPC socket；优先级高于登记发现 |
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
| `--probe-level <level>` | 字符串 | start | Liveness level `light`（默认，端点可达）/ `strict`（加身份确认） |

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

`--port`、`--quiet`、旧 `--force`、`--all`、`--file`、`--probe`、`--input`、`--transport`、`--no-fallback` 均不在 `gda --help` 中；其中 `--port` 已退役而非迁移，出现即报用法错误，其余 legacy 名按 manifest `flag_migrations` 迁移到新名。

选项支持 `--opt=value` 与 `--opt value` 两种形式；`--` 之后全为位置参数。`--id`/`--project` 互斥；`--port` 已退役，传入报用法错误。
### 退出码（[`src/errors.ts`](../../../cli/src/errors.ts)）

与 `gda --help`、`cli/src/errors.ts` 的 `ExitCode` 及 `gda commands --json` 的 `exit_codes` 一致，共六态；`可重试` 列只给出通用策略，业务载荷的 `retryable` 字段优先。

| 码 | 名称 | 语义（与 help 文案一致） | 可重试性 |
|---|---|---|---|
| 0 | `Success` | success | 否（已成功） |
| 1 | `ToolFailure` | tool or business failure（业务载荷含 `error`，读载荷不读传输层） | 条件重试：仅当载荷带 `retryable=true`；否则先读状态确认副作用是否落地 |
| 2 | `Transport` | transport or environment failure（连接拒绝、超时、IPC 帧错误、引擎缺失、文档导出失败） | 是（传输侧可重试；但 IPC 请求已写出时结果未知，**不得重发**） |
| 3 | `Usage` | usage error（未知命令、缺参、非法选项） | 否（须修正用法） |
| 4 | `ConfirmationRequired` | confirmation required (nothing was sent) | 否（须显式加 `--confirm` 后重新调用） |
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
- `gda list`（`editor.list`）支持 `--all-projects`（含未运行工程）、`--projects`（按工程聚合）、`--stale`（仅非存活）；`--socket <path>` 可直连指定端点（不扫描端口）；条目 `live` 保留布尔并新增 `liveDetail {pid, endpoint}` 两级。
- IPC 通道：`--socket <path>` 或 per-instance 登记的 `endpoints.ipc` 使 `gda call` 直连插件原生通道；帧为 4 字节大端长度前缀 + JSON（单帧 4 MiB），首帧发 `{v:1,kind:"auth",id,params:{gda_token}}` 并回 `auth_response`；工具调用走 `call.start` / `call.get`。Windows 走 loopback TCP，POSIX 走 AF_UNIX。请求一旦写出即不重发，鉴权失败不回退（见 [端口与实例登记](ports.md)）。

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

目标选择支持 `--id` / `--socket` / `--project` / cwd，解析为**四级优先链**，每一级记录来源（`source`）与链位（`chain`）：

| 优先级 | 链位 `chain` | 来源 | `source` | 行为 |
|---|---|---|---|---|
| 1 | `id` | `--id` | `id` | CLI 本地注册表按实例 ID 查找，须进程存活 |
| 2 | `socket` | `--socket` | `cli` | 显式 IPC socket 路径，直连插件端点 |
| 3 | `plugin-index` | `--project` / cwd | `project` / `cwd` | `readPluginInstanceIndex` 遍历 `<gda_home>/projects/*/instances/*.json`，按 `project_path` 匹配 |
| 4 | `cli-registry` | `--project` / cwd | `project` / `cwd` | CLI 本地 `cli-instances.json` 按工程路径找存活实例 |

`--port` 与 `GODOT_AUTOPILOT_PORT` 均已退役：出现即报用法错误（`RETIRED_FLAGS` / `rejectPortSelector` / `rejectLegacyTransportEnv`）。无显式选项时的环境链为 plugin-index → cli-registry；均未命中时报 `no running Godot Autopilot instance for <path>`。连接失败时错误信息携带命中的来源与链位，便于回溯。

**存活校验两级**（[`src/probe.ts`](../../../cli/src/probe.ts)）：轻量只做端点可达探测；严格级在轻量之上加一次身份确认，可识别端点被其它服务占用的假阳性，但不校验协议内容——协议身份由 IPC 鉴权帧确认。
## 集中根与两套注册表

**集中根解析**（[`src/platform.ts`](../../../cli/src/platform.ts) `gdaHome()` / `gdaRoot()`）：`GODOT_AUTOPILOT_HOME` 显式覆写 > `os.homedir()`，其下固定目录名 `.godot-autopilot`（`GDA_HOME_DIR_NAME`），CLI 侧只有这两级。插件侧为四级（另含平台环境变量与派生兜底，候选必须是已存在目录），差异见 [端口与实例登记](ports.md)「已知限制」。

| 注册表 | 位置 | 记录者 | 用途 |
|---|---|---|---|
| CLI 本地注册表 | `<集中根>/cli/cli-instances.json`（`CLI_REGISTRY_FILE`，state dir 可由 `GODOT_AUTOPILOT_CLI_HOME` 覆写） | `gda start` | CLI 自己拉起的编辑器实例 |
| 插件 per-instance 登记 | `<gda_home>/projects/<项目>/instances/*.json` | 插件 `InstanceRegistry::write` | 所有在跑的插件实例，含 IPC 端点与令牌 |

CLI 从插件侧发现的权威来源是 per-instance 文件（`readPluginInstanceIndex`），不再读全局汇总索引。插件实例的鉴权走 `endpoints.ipc.token`，CLI 在首帧 `{v:1,kind:"auth",id,params:{gda_token}}` 中提交。
## 登记表（[`src/registry.ts`](../../../cli/src/registry.ts)）

**state dir 解析**：`GODOT_AUTOPILOT_CLI_HOME` 显式覆写 > `<集中根>/cli/`（即 `gdaRoot()` 下固定目录名 `cli`）。无法确定时报错并提示设 `GODOT_AUTOPILOT_CLI_HOME`。

**`cli-instances.json` schema**：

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
- 原子写：tmp 文件（`cli-instances.json.<pid>.tmp`）+ `rename`。
- 读改写原子化（`withRegistryLock`）：`start` 登记、`stop` 移除等改动把「加载 → 修改 → 原子写」纳入同一把锁内执行，避免并发实例登记互相覆盖。
- 加载时过滤死 pid 条目（`isAlive` 探测），有清理则写回。`isAlive` 在 Windows 上解析 `tasklist /FI "PID eq N" /NH /FO CSV` 输出的 pid 字段，**与系统语言无关**；POSIX 走 `process.kill(pid, 0)`。

## 生命周期语义

### start（[`src/commands/start.ts`](../../../cli/src/commands/start.ts) + [`src/process.ts`](../../../cli/src/process.ts)）

1. **同工程活跃实例预检**（[\`src/preflight.ts\`](../../../cli/src/preflight.ts)）：**启动编辑器之前**判断工程是否已有活跃实例，命中即**拒绝启动**（退出码 2），消息给出已有实例 pid 与端点，suggestion 给出 \`gda stop --project <工程>\` 或豁免开关。
   - **活跃判定**（任一命中）：① CLI 本地 \`cli-instances.json\` 按工程路径找进程存活条目（\`findLiveByProject\`）；② 插件 per-instance 登记中工程路径相同且进程存活的记录，再按端点可达性确认。
   - **显式 \`--socket\` / \`--id\`**：指向另一个实例的端点时不拒绝，改为在 stderr 提示冲突（已有实例 pid 与端点）。
   - **豁免开关**：`GODOT_AUTOPILOT_ALLOW_MULTI_INSTANCE`（与插件侧同名同语义，空串与 `0`/`false`/`off`/`no` 视为关闭）开启时跳过拒绝并改为告警。
   - 提示只含端口与进程号，**不含令牌等敏感信息**。
2. **Godot 可执行文件链**：`--godot` > PATH 搜索（Windows: `godot.exe`/`godot4.exe`；其他: `godot`/`godot4`）。**不读 `GODOT_PATH`，也不读 `<project>/.env`**——前者历史上仅服务 L2 引擎测试（2026-11 删除），生产环境无需嗅探；未指定且 PATH 未命中即报错并提示 `--godot`。
3. **端点**：由插件在启动时建立 GCP 原生 IPC（Windows loopback TCP 端口由 OS 分配，POSIX 用 AF_UNIX）；`gda start` 不选择或注入端口，`--port` 与 `GODOT_AUTOPILOT_PORT` 均报用法错误，就绪后从 per-instance 登记读取端点。
4. **导入预步**：默认执行 `--headless --import --path`（120s 超时，失败非致命仅告警）；`--no-import` 跳过。
5. **启动与脱父**：直连 `spawn` 拉起编辑器（stdin 忽略、stdout/stderr 重定向日志，注入插件启动环境）。Windows 置 `detached: true` 脱离父进程与控制台（避免 Bun 直系子进程随 CLI 退出被作业对象连带杀掉），再 `unref()`；**pid 由 `spawn` 直接返回**，不做端口反查。非 Windows 不设 `detached`。引擎不可执行时抛 `failed to launch the editor executable: ENOENT: …`，suggestion 为 `check the --godot path points at a runnable Godot binary`；此时编辑器未启动，不进回滚，pending 日志直接删除。
6. **就绪探测**：原生 `hello` + `gda ping`（`direct: true`，500ms 间隔，默认 60s，`--wait` 覆盖，0=不等待）；提前退出或超时均报传输错误并附日志路径。**失败回滚**（`rollbackFailedStart`）：终止编辑器并删除 pending 日志，不写登记表；终止三态均带 pid——`the editor process (pid N) was terminated` / `the editor process (pid N) had already exited` / `the editor process (pid N) could not be terminated, stop it manually: taskkill /F /T /PID N`（POSIX 为 `kill -9 N`）；日志处置附消息尾（`its pending log was removed` / `its pending log could not be removed (…)`）。
7. **登记**：就绪后经 `withRegistryLock` 原子写入 CLI 自有 registry（id = `p<pid>`），日志从 `.pending-<ts>.log` 重命名为 `<id>.log`。
8. **`--play`**：就绪后调 `play_editor_current_scene`（非致命，失败仅告警）。

### stop（[`src/commands/stop.ts`](../../../cli/src/commands/stop.ts)）

- **停止方法按窗口状态选择**（`stopMethod(force, headless)`）：显式 `--force-stop` **或目标实例 `headless: true`** 时强制停止，否则优雅停止。无窗口实例收不到不带 `/F` 的 `taskkill` 关闭请求，故必须直接强制；此时输出的 `method: "force"` 是**预期值**，不是优雅停止超时后的降级。
- **停止前端点存活二次确认**：以实例登记的 IPC 端点取 `cachedEndpointAlive` 的 TTL 探测结果；端点存在且探测为不存活（身份不符）时，仍按 pid 停止但向 stderr 告警 `IPC endpoint did not confirm identity; falling back to pid-based stop`。无缓存或已过期（返回 `null`）时静默按 pid 停止。
- **有窗口实例默认优雅**（Windows `taskkill /PID`，其他 `SIGTERM`，默认等 10s，`--wait` 覆盖）；**失败只报告**：超时未退出输出 `ok: false` + hint（`the process is still running; retry with --force`；CLI 接收的 flag 实际为 `--force-stop`），退出码 2 并**保留登记**，不会静默升级为强制停止。
- **`--force-stop` 强杀**：Windows `taskkill /F /T /PID`，其他 `SIGKILL`；仍存活报 `the process survived a force stop`。停止成功后经 `withRegistryLock` 从 registry 移除条目。
- **失败诊断识别任务存储中毒（11-18 新增）**：优雅停止失败时经 `collectTaskStorePoisoning`（[`src/commands/stop-diagnosis.ts`](../../../cli/src/commands/stop-diagnosis.ts)）读该工程最新 `gda-*.log` 尾部 64 KiB，命中签名 `task store: failed to persist` 即在 hint 输出中毒诊断（SDK FileTaskStore compaction bug on Windows，非瞬时磁盘错误）+ `retry with --force (this discards unsaved scene edits)` 风险提示；未命中保持原 hint。退出码不变，仅增诊断文本。

### restart（[`src/commands/restart.ts`](../../../cli/src/commands/restart.ts)）

- **定位规则与 `stop` 一致**：位置参数 `<id>`，或 `--id` / `--project` 二选一（同时给出报用法错误）。只作用于 **CLI 本地注册表**的实例（`source="cli"`）；插件索引中不由 CLI 拉起的编辑器（`source="plugin"`）只用于展示与寻址，不能 `stop`/`restart`。
- **流程**：定位条目 → 进程存活时按 `stop` 规则停止（**无窗口或显式 `--force-stop` 强制**；有窗口优雅：Windows `taskkill /PID`、其他 `SIGTERM`）→ 等待 `--wait` 秒（默认 10 秒）→ 从注册表移除旧条目 → 以**原工程、原 headless、原 godot 路径**调用 `start`（端点由插件重新建立；`--wait` 在此阶段生效，默认 60 秒就绪超时；`--no-import` / `--play` / `--probe-level` 随本次调用传入）→ 输出 `{ok: true, restarted: true, previous: {id, pid, port}, ...新实例视图}`。
- **端点可能变化**：IPC 端点由插件持有，重启不保证复用原端点；回包给出新实例的端点信息。
- **失败语义**：优雅停止等待超时仍未退出 → **不启动替代实例**，退出码 2，建议改用 `--force-stop` 或手工停止，并保留登记（同一工程同时开两个编辑器可能静默崩溃，见 [端口与实例登记](ports.md)「同一工程的多实例：默认拒绝」）。suggestion 同样经 `gracefulRestartSuggestion(poisoned)` 识别任务存储中毒签名并附 `--force-stop` 风险提示（11-18 新增，诊断源与 stop 相同）。启动阶段失败时，错误消息追加「原实例已被停止」。
- 目标实例本就已退出时，跳过停止与等待，直接按登记的工程 / headless / godot 路径重新拉起（端点仍由插件建立）。

### logs / list

- `logs <id>`：读 state dir `logs/<id>.log`，输出末尾 `--tail` 行（默认 50）。
- `list`：输出**合并后的实例数组**，每项 `{id, source, project, port, pid, headless, startedAt, live}`（`source=probe` 时 `pid` 为空）——
  1. **CLI 本地注册表**条目（`source="cli"`）原样输出，`live` 由 `isAlive(pid)` 实时判定；
  2. **插件 per-instance 登记**（`<gda_home>/projects/*/instances/*.json`）中进程存活且未被 CLI 条目占用的记录（`source="plugin"`，`id=instance_id`，`project=project_path`，`startedAt` 由 epoch ms 转 ISO，`live=true`），按 `startedAt` 倒序；
  3. 显式 `--socket <path>` 可达时追加对应端点条目；只探测该 socket，**不做端口扫描**。
- 空列表时输出「没有 CLI 启动或插件登记的实例，可用 `--socket <path>` 直连」，以退出码 0 结束。

## CLI 控制面

CLI 不提供本地代理端口与 REST 面；历史控制面口径只保留在 [changelog](../changelog/2026-10-23-log.md)。当前所有命令都通过 GCP 原生 IPC 连接插件。
## 本机连接协议（[`src/ipc/client.ts`](../../../cli/src/ipc/client.ts) + [`src/rpc/client.ts`](../../../cli/src/rpc/client.ts)）

**鉴权帧**：连接建立后 CLI 先发 `{v:1,kind:"auth",id,params:{gda_token}}`，插件回 `auth_response`；令牌取自 per-instance 登记的 `endpoints.ipc.token`，显式 `--socket` 时也可由 `GODOT_AUTOPILOT_IPC_TOKEN` 提供。Windows 走 loopback TCP，POSIX 走 AF_UNIX，帧为 4 字节大端长度 + UTF-8 JSON（单帧 4 MiB）。

**现役方法**：`hello`、`capabilities.get`、`catalog.list`、`catalog.search`、`catalog.describe`、`call.start`、`call.get`、`events.subscribe`、`events.resume`。请求体为 `{v:1,kind:"request",id,instance_id,method,params:[{key,value,typed_value?}],trace,deadline_ms}`。

**工具调用**：`catalog.list` / `catalog.search` / `catalog.describe` 做发现，`call.start` 提交工具名、参数与 `confirm`，`call.get` 按 `task_id` 取回结果；`events.subscribe` / `events.resume` 承载事件流。没有握手方法或通知方法，也没有 SSE / HTTP 响应解析通道。

**不重发契约**：请求一旦写出，超时或断连不重发，按传输错误退出码 2 并提示结果未知；鉴权失败也不回退到无鉴权通道。
## 与技能书阶梯的关系

三级调用阶梯（[`godot-autopilot/SKILL.md`](../../../skills/godot-autopilot/SKILL.md)）：

1. **CLI 原生命令**（agent 直接执行）
2. **工具调用命令**（`gda call <tool>`，注册路径 `tool.call`，本载体；`bunx`、全局安装、独立二进制是同一载体的三种分发方式）
3. **手动兜底**（无 CLI 可用时，按 `gda --help` 与日志手工操作）

技能结构为 1 张入口卡 + 23 篇 references（CLI-first 自包含）；`gda install skills [--prune]` 安装到 `~/.agents/skills`，`--path <dir>` 可装到项目级目录（如 `<project>/.agents/skills`），`gda skills list|show` 读取内置副本。

`version_sync_guard` 扫描 `skills/` 下全部文本文件与根 `README*.md` / `INSTALL*.md`，断言其中每一处版本钉均与根 `VERSION` 同值（`VERSION` 与 `CLI_VERSION` 两个值源一并核对），非版本引用（如 `#develop`）只登记、不参与比对；覆盖范围以守卫脚本为准。

## C++ 重写（产物 `gda-cpp`，双轨期）

CLI 正在从 Bun/TS 迁移到 C++17 单二进制。双轨期产物名为 `gda-cpp`，与 TS 版 `gda` 并存，切换阶段才改名；契约（命令面、JSON 字段与顺序、退出码、存储格式、环境变量、用户可见文案）在迁移期内冻结，内部结构重新设计。

| 目标 | 类型 | 作用 |
|---|---|---|
| `gda_protocol` | 静态库 | GCP 信封、帧、令牌与 JSON 值的协议侧复用，不引入线程 |
| `gda_cli_core` | 静态库 | 命令表、输出层与平台层，不直接依赖引擎 |
| `gda_cli`（产物 `gda-cpp`） | 可执行 | 入口：argv、二进制 stdio 与中断状态机 |

目录职责：

- `src/cli/spec/`：编译期命令表与 manifest 导出。`command_spec.hpp` 声明类型与访问器，各组 `*_commands.hpp` 保存该组声明顺序的表项，`command_tables.hpp` 聚合组、别名、flag 迁移、退出码与 manifest 顺序；`gda commands --json` 的字段集合与顺序由同一张表派生。表上挂编译期断言：命令路径唯一、别名目标存在、flag 名唯一且冲突目标已声明、组存在、退出码覆盖六态、manifest 顺序覆盖每条命令，并把命令面冻结为 20 组 / 112 条。
- `src/cli/model/`：有序 JSON 值（保留键序）、ECMAScript 兼容的数字格式化、保留文档键序的解析器、信封构造与归一化、payload 提取（text/image、`--raw` 脱敏、`--project-results`、内层错误识别）与六态退出码映射。
- `src/cli/platform/`：唯一允许出现平台条件编译的目录，上层零 `#ifdef`。职责为路径与文件系统（Windows 全走宽字符 API）、环境变量（区分未设置与空串）、ISO-8601 毫秒时钟、终端入口与中断状态机、socket 连接与等待原语、进程控制（创建与脱父、存活判定、创建时间身份、优雅与强制终止）、独占创建文件锁与原子替换。`platform/process.hpp` 与 `platform/lock.hpp` 是能力声明面，`process_common.cpp` 与 `lock.cpp` 的平台无关逻辑在两端共用。
- `cmake/sources/cli_foundation.cmake` 与 `cli_unit_sources.cmake`：生产源与 L1 源清单；新增编译单元必须同批登记，由 `source_manifest_guard` 做双向闭包校验。
- `tests/cli/`：黄金采集与对比工具（`golden_capture.ts` / `golden_compare.ts`，隔离环境 + 归一化后逐字节比对），以及 `gda_cli_tests`（库级单测）与 `gda_cli_contract_tests`（字节契约）两个 gtest 目标；`gda_cli_process_helper` 是进程用例的专用夹具二进制。
- `tests/guard/platform_isolation_guard.ts`：断言 `src/cli/platform/` 之外不出现平台头文件、平台宏与条件编译，把「平台差异只在此目录」从约定变成可执行检查。

## 已知限制

- **`bun pm pack` 要求 `package.json` 有 `version`**：bunx 从 git 安装不需要该字段，故 `package.json` 未加 `version`（保持与根 `VERSION` 单一来源一致）。
- **`file:` 依赖 EPERM**：本机 `file:` 协议依赖有 EPERM 环境限制；git/tarball 路径（`github:...`）不受影响，故分发走 git 而非本地 pack。
- **集中根解析比插件简单**：CLI 两级 vs 插件四级（见上文「集中根与两套注册表」），覆写或异常 HOME 环境下两者可能分叉。**这是分工不同而非校验缺失**——CLI 无「自行推断家目录」的派生层，插件侧的存在性校验在 CLI 侧没有适用对象；判定依据见 [核心模块](core.md)「集中根解析」的两级校验口径结论。

## 测试

| 层 | 位置 | 规模 | 说明 |
|---|---|---|---|
| TS 单测 | [`cli/tests/`](../../../cli/tests/) | 69 个 `*.test.ts` 文件、源码 `test()`/`it()` 静态声明 611 项（本轮只读静态复算，未运行测试；实测 pass/skip 以 [tests.md](../tests.md) 为准） | `bun test cli/tests` |
| ctest `cli_unit` | [`tests/CMakeLists.txt`](../../../tests/CMakeLists.txt) | 直接执行 `bun test cli/tests` | Bun 缺失即 configure 失败，无 SKIP 降级 |
| ctest `cli_contract` | [`cli/tests/contract.test.ts`](../../../cli/tests/contract.test.ts) | CLI 载体 mock conformance | bun 驱动 gda CLI；Bun 缺失即 configure 失败，无 SKIP 降级 |
| ctest `version_sync_guard` | [`tests/guard/version_sync_guard.ts`](../../../tests/guard/version_sync_guard.ts) | 全部版本钉与 `VERSION` 同值 | 扫描 `skills/` 全部文本文件 + 根 `README*.md` 的每一处版本钉，另含 `VERSION` 与 `CLI_VERSION` 两个值源 |

## 相关页面

- [端口与实例登记](ports.md) — 原生端点、per-instance 登记与四级发现链
- [支撑模块](support.md) — 编辑器 UI、技能书与参考文件（1 张入口卡 + 23 篇）
- [安全边界与并发契约](../security_contract.md) — CLI 安全包络（§3.4）
- [测试体系](../tests.md) — ctest 注册点与 TS 单测计数
- [项目总览](../overview.md) — 目录树中的 `cli/`