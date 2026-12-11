# CLI 载体（`src/cli/`，命令 `gda`）

> timestamp: 2026-12-08
> 载体形态：单一 C++17 可执行文件（构建目标 `gda_cli`，产物 `gda-cpp`；发布与安装名为 `gda` / `gda.exe`），零运行时依赖，不需要 Bun、Node 或任何脚本运行时。

## 定位与分发

`gda` 是技能书调用阶梯的第二级：它自己完成工程发现、实例寻址、IPC 调用与离线资料查询，只把真正的编辑动作交给运行中的插件。分发面只有三条：

| 通道 | 产物 | 说明 |
|---|---|---|
| 一键脚本 | `scripts/install.sh` / `scripts/install.ps1` | 下载发布资产、校验 `sha256sums.txt`、解包到 `~/.godot-autopilot/bin`、写自更新清单（`~/.godot-autopilot/cache/manifests/cli-<version>.json`） |
| 手工发布包 | `gda-<version>-windows-x64.zip`、`gda-<version>-linux-x64.tar.gz`、`gda-<version>-linux-x64-musl.tar.gz`、`gda-<version>-macos-arm64.tar.gz`、`gda-<version>-macos-x64.tar.gz` | 由 [release.yml](../../../.github/workflows/release.yml) 的 `cli` / `cli-musl` 作业产出；macOS 产物为 arm64+x86_64 universal，并做 ad-hoc 签名 |
| 自更新 | `gda update cli` → 子进程 `--apply-update` | 两段式替换：父进程退出后写临时文件、备份旧二进制、原子替换、跑 `--version` 校验，失败恢复备份 |

源码构建路径见 [INSTALL.md](../../../INSTALL.md) 的 Option C：`cmake --preset release -DGDA_ENABLE_TESTS=OFF` + `cmake --build --preset release --target gda_cli`。

## 布局与分层

| 层 | 目录 | 职责 |
|---|---|---|
| 入口 | [main.cpp](../../../src/cli/main.cpp) | argv 预处理、`--format` 预检、`commands` 子命令、帮助分发、分组/legacy/别名派发、上下文装配 |
| 规格层 | [spec/](../../../src/cli/spec/) | 命令表与选项解析：`command_spec.hpp`、生成的 `command_tables.hpp` 与 20 个分组头、`global_flags.hpp`、`parse_options.hpp`、`command_tokens.hpp`、`help.hpp` |
| 模型层 | [model/](../../../src/cli/model/) | JSON 文本/值/解析（保序）、信封、payload、退出码、版本输出 |
| 平台层 | [platform/](../../../src/cli/platform/) | Win32 与 POSIX 两套实现：进程、网络、stdio、锁、时钟；平台分支只允许出现在这里 |
| 服务层 | [services/](../../../src/cli/services/) | session（握手与帧）、gcp（请求/响应）、target（寻址与探测）、store（注册表/任务/缓存）、docs（引擎文档分桶）、skills（资产与安装）、archive（inflate/zip/校验和、发布资产下载）、monitor（离线采集分析）、update（自更新）、crypto（SHA-256） |
| 应用层 | [app/](../../../src/cli/app/) | 输出封装、native 工具调用（`call.start`）、离线工具目录、`commands/` 下的各命令实现与派发；`domain_params` 承载 domain 命令的 flag→工具参数映射，`debug/test/job_sequences` 承载多步命令 |

分层约束：`app` 依赖 `services` 与 `model`，`services` 依赖 `platform`，反向依赖一律禁止；命令实现只通过 `CommandContext` 拿到选项、工作目录、根目录与目标缓存。

## 命令表与契约

- 命令面是**生成数据**：20 个分组、112 条命令，源在 `src/cli/spec/command_tables.hpp` 与各分组头文件，`gda commands --json` 输出与之一致。
- 别名表与旗标迁移表也在 spec 层（例如 `stop` → `editor.stop`、`install plugin` → `install.plugin`）；解析顺序是「两词别名 → 单词别名 → 分组 → legacy → 未实现」。
- 契约块：设置 `GDA_CLI_CONTRACT=1` 时 `gda commands --json` 追加 `contract`（命令路径、全局/局部旗标、别名、迁移、状态字段、信封键、动作、GCP 错误码→退出码、信封与 IPC 协议版本），供守卫消费；默认输出字节不变。
- 信封字段顺序固定为 `schema_version, ok, command, data, error, meta, warnings`；`meta` 为 `request_id, instance_id, project, duration_ms`（可追加命令自有字段）；`error` 为 `code, message, retryable, request_sent`（可选 `suggestion`、`details`）。
- 退出码六态：0 成功、1 工具/业务失败、2 传输/环境失败、3 用法错误、4 需要确认、130 中断；`error.code` 由退出码派生（`TOOL_FAILURE` / `TRANSPORT_FAILURE` / `USAGE_ERROR` / `CONFIRMATION_REQUIRED`）。

## 平台层

- 平台隔离是硬约束：Windows 头文件（`windows.h`、`winhttp.h`、`tlhelp32.h`）与 POSIX 头文件只出现在 `src/cli/platform/`，其余代码通过 `platform::` 声明调用。
- 进程原语：`process_launch`（脱父、日志重定向）、`process_is_alive`（含僵尸识别与回收）、`process_start_time_millis`（pid 复用判别）、`process_terminate`（优雅/强制、进程树）、`process_wait_for`（带超时等待与退出码）。
- 日志句柄在 Windows 上以 `FILE_SHARE_DELETE` 打开，使运行中的实例日志可被改名（`{id}.log`）。
- 锁：`platform::lock` 提供 `Acquired/Busy/Failed` 三态，默认 2 s 超时、50 ms 重试、10 s 陈旧判定；注册表与缓存写入都在锁内完成。
- 网络：只绑环回；TCP 与 Unix socket 走同一套 channel 抽象。

## 服务层要点

**session**：连接后先发认证帧，帧头为 4 字节大端长度；认证前上限 8 KiB、认证后 4 MiB；请求 id 匹配时去掉 `r-` 前缀；超时后不再重发，失败信封的 `request_sent` 如实反映是否已写出请求。

**gcp**：请求帧参数按键排序、携带 traceparent 与 deadline；响应解析后按 `result` / `error` 分叉，错误文本与退出码按错误码表映射。

**target**：四级寻址链（`--socket` / `--id` / `--project` / 当前工程 + 活体探测）；light 探测看端点存活，strict 探测需要 hello 握手；`--id` 只匹配 unix-socket 插件记录；端点存活结果缓存 5 s。

**store**：`cli-instances.json`（未知字段原样保留、死 pid 剪枝后原子改写、孤儿 tmp 清理）、任务存储、缓存清单；所有读取都在锁内。

**docs**：分桶键为 `x.y` 或 `x.y-status`，桶内 `extension_api.json` + `meta.json`（schema/key/engine/source_binary/synced_at/bytes/sha256）；引擎解析链为 `--godot` > 活体实例 > `project.godot` 的 `config/features` > 最新缓存 > PATH；导出命令为 `godot --headless --dump-extension-api-with-docs`，120 s 超时，失败退出 2 且不回退旧缓存。

**skills**：资产摘要由技能树逐文件（仅 markdown、CRLF 归一、按 UTF-16 长度计量）计算 `tree_digest` 与 `content_digest`；安装写 `.gda-skills-manifest.json` 并在写后重新验签；`sync --prune` 才清理退役书目。

**archive**：内置 RFC1951 inflate（stored/fixed/dynamic）与 zip 解析（拒绝 zip64，仅 store/deflate），逐条目校验 CRC32 与解压后大小；`zip-slip` 防护在规范化后拒绝绝对路径、盘符、NUL 与 `..` 段；解压到暂存目录后原子搬迁。

**update**：`--apply-update` 校验来源/目标/期望版本与父进程，等待父进程退出后替换并校验 `--version`；失败恢复备份并写 `cache/update-result.json`；启动时清理 `.gda*-new-*` 残留。

## 生命周期

- `start`：多实例预检（注册表 + 插件登记，`GODOT_AUTOPILOT_ALLOW_MULTI_INSTANCE` 可豁免）→ 引擎解析 → 可选 `--headless --import` 预步（120 s，失败仅告警）→ 脱父启动并写 pending 日志 → 就绪轮询（500 ms、默认 60 s、`--wait` 覆盖）→ 失败回滚（终止进程、删除日志、不写登记）→ 成功后日志改名并加锁登记。
- `stop`：选择器解析（位置 / `--id` / `--project`，注册表优先、插件登记兜底）；`--force-stop` 或 headless 强制，其余优雅；超时只报告失败并保留登记，不静默升级。
- `restart`：同规则定位；停止失败不启动替代实例；成功后按原工程、原 headless、原 godot 路径重启。

## 测试与门禁

| 层 | 命令 | 规模 |
|---|---|---|
| CLI 单元与契约 | `ctest --preset debug -R "cli_unit|cli_contract"` | `gda_cli_tests` 219 项 + 契约夹具 |
| 黄金对比 | `bun tests/cli/golden_compare.ts --exe build/debug/gda-cpp.exe` | [golden.jsonl](../../../tests/data/cli_golden/golden.jsonl) 280 条逐字节比对 |
| 守卫 | `ctest --preset debug -L guard` | 38 项，含五个守卫的漂移注入自测；`skills_guard` 与 `cross_language_contract_guard` 消费 CLI 契约块 |
| 发布路径 | 本地 `cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release -DGDA_ENABLE_TESTS=OFF` | 产物 `--version` 与 `VERSION` 一致、打包并生成 `sha256sums.txt` |

写路径黄金（如 `install skills`）需要设置 `GDA_GOLDEN_ROOT` 指到可写目录；CI 与真机默认使用系统临时目录。

## 构建目标与预设

- 目标：`gda_cli`（可执行文件）、`gda_cli_core`（静态库）、`gda_cli_tests`（gtest 套件）、`gda_cli_process_helper`（进程/生命周期夹具）；源清单在 [cli_foundation.cmake](../../../cmake/sources/cli_foundation.cmake) 与 [cli_unit_sources.cmake](../../../cmake/sources/cli_unit_sources.cmake)，两份清单必须双向闭合。
- 预设：`debug` / `release`（Ninja）与 `debug-portable` / `release-portable`（平台生成器）。
- CI：[ci.yml](../../../.github/workflows/ci.yml) 的 `cli-cpp` 在 ubuntu / windows 构建并跑 CLI 测试（macOS 的 CLI 用例并入 `build (macos)` 作业，单次 macOS 占用减半），`cli-sanitizers` 在 Linux 上跑 ASan/UBSan；发布由 [release.yml](../../../.github/workflows/release.yml) 的 `cli` / `cli-musl` 作业承担。

## 已知限制与偏差

- `gda shell run` 不本地起进程，统一转发插件的 `shell_run` 工具；CLI 侧没有独立 shell 执行面。
- strict 探测依赖插件 hello 握手；插件未就绪时只会回退到 light 判定。
- `--id` 只匹配 unix-socket 插件记录（与 TS 版 `socketMatchesOwner` 对齐），TCP 记录需用 `--project`。
- `install plugin` 遇到运行中实例先优雅停止再替换，安装完成后按原工程重启；停机超时才拒绝替换并提示手动关闭。
- 引擎文档的 `engine`/`cache` 对象形状由 C++ 侧统一补齐（TS 会省略未解析字段）；查询结果字段已逐字段对齐。
- `--apply-update` 的父进程校验在服务层可被显式覆盖（仅测试使用），CLI 入口始终校验。
- macOS 与 Linux 的真实产物由发布流水线产出；本地仅验证了 Windows release 构建、打包与校验和。

## 相关页面

- [构建体系](../build.md)
- [测试体系](../tests.md)
- [技能书与安装](../modules/skills.md)
- [安全契约](../security_contract.md)
- [页面索引](../index.md)
