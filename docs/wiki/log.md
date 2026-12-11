# 维护日志摘要

> 详细记录见 `changelog/<YYYY-MM-DD>-log.md`，每条记录 `<YYYY-MM-DD-HH>` 精确到小时；本摘要仅保留最近 7 天（按有变更的日期段计，最新一段 2026-12-11；更早的批次留档在 changelog 目录，如 [2026-10-10-log.md](changelog/2026-10-10-log.md)）。
>
> changelog 内的相对链接指向记录当时的源码路径；部分目标已随后续重构删除或迁移，按历史记录阅读，不代表当前文件布局。

## 2026-12-11

- **0.3.8 发布收口**：根 `VERSION` 去 `-dev` 后缀为 `0.3.8`，`generated/version.hpp` 的 `GDA_VERSION` 由重新 configure 派生；README 版本钉同步为 `0.3.8`。新增发布说明 [release-notes/0.3.8.md](../release-notes/0.3.8.md)，汇总 C++ CLI 迁移、技能册拆分、发布签名撤除、CI/Release 三平台矩阵与安全/e2e/工程加固。`build.md` / `tool_surface_report.md` / `modules/ports.md` 的“当前版本”表述与 `timestamp` 同步。本轮只更新版本与文档，发布动作另行执行。详见 [changelog/2026-12-11-log.md](changelog/2026-12-11-log.md)。
- **别名退役移除虚构版本承诺**：`tool_lifecycle` 的 `0.4.0` / `0.6.0` 版本窗口与「`0.y.x` 默认只递增 `x`」的迭代路线冲突，改为「别名按显式清理流程退役，不绑定具体版本」；两个常量置空，结果在字段为空时不下发版本标记，并同步相关测试、工具面文档与 0.3.8 发布说明。`skill_gen_test` 保留这两个字面量作禁止回流的漂移词；历史发布说明不回溯改写。详见 [changelog/2026-12-11-log.md](changelog/2026-12-11-log.md)。
- **文档与代码一致性审计**：修正技能书口径（5 册 / 28 个 `.md` / `SKILL_COUNT=5`）、`skill_gen` 用例清单旧名、README 中已失效的 `bunx` 安装入口，并按运行时 `ctest -N` 刷新测试计数（1604）与高风险档位数（24）；核对一致的 CLI 命令面、macOS universal 产物、冻结契约字符串等未改动。四个文档守卫及自测 8/8、技能与契约单测 27/27 通过。详见 [changelog/2026-12-11-log.md](changelog/2026-12-11-log.md)。
- **遗留测试红灯收口**：删除 `gdscript_wrap.hpp` 的违规 C++ 注释使 `comment_guard` 通过；用当前 CLI 重采 CLI 黄金样本，修复技能摘要 golden 失配；`JobSequenceTest` 12 项系本机 Temp 目录导致 gtest 捕获 stdout 失败，改用项目内可写临时目录后通过，不动源码。全量 ctest 全绿（1 跳过、1 禁用）。详见 [changelog/2026-12-11-log.md](changelog/2026-12-11-log.md)。

## 2026-12-06

- **0.3.8-dev 开发周期启动**：根 `VERSION` / `CLI_VERSION` 由 `0.3.7` 升为 `0.3.8-dev`，`cli/assets/skills.json` 由官方脚本重建（仅 `version` 与 `content_digest` 变化，新 digest `6fdea2a5…`）；`build.md`（版本规则与 release validate 表两处）/ `modules/cli.md` / `tool_surface_report.md` 的“当前版本”表述同步为开发版并更新 `timestamp`。`cmake --preset debug` 重新 configure 成功，`GDA_VERSION` 为 `0.3.8-dev`，守卫 `-L guard` 34/34 通过。未打 tag / 推送 / 发布。详见 [changelog/2026-12-06-log.md](changelog/2026-12-06-log.md)。

## 2026-12-05

- **0.3.7 发布收口**：根 `VERSION` / `CLI_VERSION` 去 `-dev` 后缀为 `0.3.7`，`cli/assets/skills.json` 由官方脚本重建；新增发布说明 [release-notes/0.3.7.md](../release-notes/0.3.7.md)，汇总 GCP 原生控制面收敛、JSON-RPC 与 HTTP 传输残留退场、工具面收缩与端到端修复。`build.md` / `modules/cli.md` / `modules/ports.md` / `tool_surface_report.md` 的“当前正式版”表述与 `timestamp` 同步。本轮只更新版本与文档，发布动作另行执行。详见 [changelog/2026-12-05-log.md](changelog/2026-12-05-log.md)。
- **发布面文档口径校正与守卫补盲**：退出码统一为六态（`INSTALL.md` 与 `modules/cli.md`）；五语 README 徽章与正文统一为 251 工具 / 317 别名 / 24 篇技能书，`gamejam.md` 的 e2e 硬验收口径同改；`gda status` 端点说明改为 `ipc_kind` + 登记 `endpoints.ipc`；0.3.6 发布说明两处死链改为行内代码。[wiki_guard](../../tests/guard/wiki_guard.ts) 新增发布说明相对链接检查（`missing-relative-link`）；五语 README 数值核对（`readme-drift`）随后按入口文档口径撤销，见下条。详见 [changelog/2026-12-05-log.md](changelog/2026-12-05-log.md)。
- **工具页与 CLI 口径复算**：B 组补齐 Monitor 域并复算为 21 域 114 工具（A 133 + B 114 = 247），修正 5 处副作用列；A 组 2 处副作用列改 `WritesFile`、`resource_import` 补 `import_status`；`gda --help` 顶层入口更正为 21 个、常用入口表 38 条；tool_base_design 的 flag 计数改按 builder 派生口径。`wiki_guard` 新增工具页一致性检查（`tool-page-drift`），自测 17 例，守卫 `-L guard` 36/36 通过。详见 [changelog/2026-12-05-log.md](changelog/2026-12-05-log.md)。

- **撤销 README 数值守卫并前置文档守卫**：`wiki_guard` 删除 `readme-drift` 规则（`README_SPECS`、`checkReadmeNumbers` 与 2 条自测用例），原因是五语 README 已重写为不承载随版本漂移的计数，强制数值存在会让每次文案重写变成假红灯；[conventions.md](conventions.md) 补「数值单一来源」约定，[tests.md](tests.md) 标注 1356 为 Linux 注册点（Windows 实测 1351）。CI 新增 `docs-guards` 早期作业（wiki / source-manifest / install-docs 守卫，不需要编译），`build` 矩阵 `needs` 它，文档类违规不再等 10~20 分钟构建后暴露。验证：自测 17/17、实扫 `331 path references, 35 release-note links, alias=317, catalog=251`、`ctest --preset debug -L guard` 36/36。详见 [changelog/2026-12-05-log.md](changelog/2026-12-05-log.md)。

- **发布前遗留问题收口**：[release.yml](../../.github/workflows/release.yml) 的 `test` 作业把文档守卫（`wiki_guard` 含自测、`source_manifest_guard`、`install_docs_guard`）提到 Configure/Build 之前；[conventions.md](conventions.md) 守卫表按实测重写为 18 个常规守卫 + 18 个自测项（补齐 layering / no_mcp / no_mcp_json / tool_metadata / install_script / cross_language_contract / test_inventory / wiki 等），[tests.md](tests.md) 守卫清单同步补全并标注 1356 为静态注册点，[build.md](build.md) 的 CI/Release 作业描述按实际流水线重写（Linux 1356 / Windows 1351，差额含 `engine_smoke` 与 `engine_smoke_manual` 的 if/else 互斥）；`cli/tests/contract-interrupted.test.ts` 的固定临时目录改为 `afterAll` 清理，`.gitignore` 增加兜底；`release.yml` 的 `Build test targets` 补 `gda_contract_server`（`cli_contract_e2e` 挂到 `gcp_contract` 标签后发布侧漏构建该目标）。验证：自测 17/17、实扫 OK、`ctest --preset debug -L guard` 36/36。详见 [changelog/2026-12-05-log.md](changelog/2026-12-05-log.md)。

- **撤除发布资产签名信任锚**：单人维护下 Release 仅有维护者可上传，ed25519 签名与验签引导器安装脚本不产生实际防护却绑定私钥配置，遂整体撤除——删除 `trust.ts` / `keys.json` / `verify_release.ts` / `install_script_guard`，下载、缓存与自更新回归「仅对照 `sha256sums.txt` 校验摘要」，发布流水线去掉 `Sign checksums` 与 `.sig` 资产；发布说明、守卫表与计数同步（`-L guard` 34 项、ctest 注册点 1354）。验证：configure 后 `ctest -N` 1349、`-L guard` 34/34、typecheck 与相关 CLI 测试通过。详见 [changelog/2026-12-05-log.md](changelog/2026-12-05-log.md)。

## 2026-11-30

- **0.3.7-dev 开发周期启动**：根 `VERSION` / `CLI_VERSION` 由 `0.3.6` 升为 `0.3.7-dev`，`cli/assets/skills.json` 由官方脚本重建（仅 `version` 与 `content_digest` 变化）；`build.md` / `modules/cli.md` / `modules/tools_ops_a.md` / `tool_surface_report.md` 的“当前版本”表述同步为开发版并更新 `timestamp`。`cmake --preset debug` 重新 configure 成功，`GDA_VERSION` 为 `0.3.7-dev`，守卫 ctest 12/12 通过。未打 tag / 推送 / 发布。详见 [changelog/2026-11-30-log.md](changelog/2026-11-30-log.md)。

- **0.3.6 发布收口**：根 `VERSION` / `CLI_VERSION` 去 `-dev` 后缀为 `0.3.6`，`cli/assets/skills.json` 由官方脚本重建；新增发布说明 [release-notes/0.3.6.md](../release-notes/0.3.6.md)，汇总 CLI 原生控制面迁移、技能书单语化、可靠性修复与真实引擎 smoke 门禁。`build.md` / `modules/cli.md` / `modules/tools_ops_a.md` / `tool_surface_report.md` 的“当前正式版”表述与 `timestamp` 同步。本轮只更新本地版本与文档，发布动作另行执行。详见 [changelog/2026-11-30-log.md](changelog/2026-11-30-log.md)。

## 2026-11-25

- **0.3.5 正式发布收口**：根 `VERSION` / `CLI_VERSION` 去 `-dev` 后缀为 `0.3.5`，`cli/assets/skills.json` 由官方脚本重新生成；新增发布说明 [release-notes/0.3.5.md](../release-notes/0.3.5.md)，汇总脚本能力、确认协议、hello 握手、C# 供给、场景持久化与 CI 跨平台稳定性修复。`build.md` / `modules/cli.md` / `modules/skills.md` / `modules/tools_ops_a.md` / `tool_surface_report.md` 的“当前正式版”表述与 `timestamp` 同步。仅改本地文件，未打 tag / 推送 / 触发发布流程。详见 [changelog/2026-11-25-log.md](changelog/2026-11-25-log.md)。
- **根因修复批次**：脚本能力模型统一编辑器可运行性与运行时可挂载性，`update_autoloads` 接受非 Tool C# 脚本；GCP 原生 call.start 确认参数归一；`gda:hello` 握手替代 fire-and-forget ready 并提供 `ready_diagnosis`；C# autoload 显式供给与缺桥诊断；play 响应显式报告 Godot 运行前 autosave。详见 `.handoff/evidence/ST-01/summary.txt` 与 `.handoff/STATE.md`。

## 2026-11-24

- **游戏运行时监视器**：编辑器启动的游戏运行逐帧记录 59 项引擎监视器与自动发现的标准 API 自定义监控，JSONL 落盘；新增 `game_monitor` 工具与 `gda monitor` CLI，支持按会话调取与离线分析。工具面 252→253、ctest 1101 全绿。详见 [changelog/2026-11-24-log.md](changelog/2026-11-24-log.md) 与 [modules/game_monitor.md](modules/game_monitor.md)。

## 2026-11-23

- **知识库增量维护（代码质量治理与安全加固批次）**：上次同步点 `b349cb5`（2026-11-21），以 `git diff b349cb5` 定界，覆盖 11-21 尾至 11-23 的提交与工作树改动；本轮不升版，`VERSION` / `CLI_VERSION` 保持 `0.3.4-dev`。按真实源码同步受影响页面段落，逐页 `timestamp` 统一为 `2026-11-23T17:28:29+08:00`，页头审计日期同步 `2026-11-23`。要点：ST-01～ST-05 代码质量治理（受保护配置键、trash confirm、反序列化边界、IPC token 契约、公共 util 与按键统一、提示词漂移修正）、多分支安全加固（路径 containment、资源事务、可信回滚、元工具 elicitation/递归守卫、部署/安装/存储可靠性）、CLI 命令面 22→23 与单测口径重算、技能合并 `gda-change-gate`。程序化测试未统一运行，数值以静态源码核算为准，实测口径见 [tests.md](tests.md)「数值核算总表」。详见 [changelog/2026-11-23-log.md](changelog/2026-11-23-log.md)。

- **0.3.4 正式发布收口**：根 `VERSION` / `CLI_VERSION` 去 `-dev` 后缀为 `0.3.4`，`cli/assets/skills.json` 由官方脚本从新 `VERSION` 重新生成；wiki 中五处「当前开发版 0.3.4-dev」陈述改为正式版并同步页头日期与 `timestamp`；新增发布说明 [release-notes/0.3.4.md](../release-notes/0.3.4.md)，汇总工具面压缩（459→252）、技能与 e2e 重组、旧协议 SDK 0.3.12 升级与 ST-01～ST-05 质量治理。仅改本地文件，未打 tag / 推送 / 触发发布流程。详见 [changelog/2026-11-23-log.md](changelog/2026-11-23-log.md)。

## 2026-11-21

- **e2e 技能合并为多子代理四阶段闭环**：删除 `gda-e2e-testing` 与 `gda-e2e-analysis`，新建 [`gda-e2e-loop`](../../.agents/skills/gda-e2e-loop/SKILL.md)，全程由四个独立子代理分工（主代理只做总控）：阶段1 盲测不读源码 → 阶段2 分析定案 + 独立审查复核（真伪三分类）→ 阶段3 修复子代理在独立 feature 分支逐步修复（需授权）→ 阶段4 盲测复测回归。新增固定覆盖任务书 `assets/fixed-task-brief.md`（12 功能单元 + 6 组合场景），不抽题、以覆盖全部 252 canonical 工具为硬验收，新增组合链连锁反应表；共享改进库 HARNESS_LIBRARY 随新技能迁移。「同上下文自审偏差」前提已联网核实（属实、证据强），并据文献把「独立 + 外部 grounding + 盲测」写成硬机制；报告产物统一改到 `.handoff/report/<轮目录>/`（不再放项目根目录）。同步更新 tests.md / gamejam.md / tests/README.md 及历史 changelog 引用。详见 [changelog/2026-11-21-log.md](changelog/2026-11-21-log.md)。

## 2026-11-19

- **旧协议 SDK 0.3.12 依赖升级（历史）**：gitlink `93e18ef` → `7a62e63`（tag `0.3.12` dereferenced commit `7a62e636bceeab63c07d820b85a60414a430ea06`），修复 Windows 上 FileTaskStore 压缩句柄冲突导致的 task store 中毒；六处版本 pin 同步为 `0.3.12` / `7a62e63`，页头审计日期与 frontmatter `timestamp` 同步，历史条目未改写；CLI 中毒诊断兜底保留。GDA 业务源码零改动，不升版。详见 [changelog/2026-11-19-log.md](changelog/2026-11-19-log.md)。

## 2026-11-18

- **会话可靠性增强（ST-01 行为修复归并概述）**：任务存储路径回归集中根 `<gda_home>/.godot-autopilot/tasks/`（tasks_enabled lifecycle path 同值）；SDK 日志桥装配时抬到 ≥Error 并路由 LogSystem（task store 前缀归 Tools）；CLI stop/restart 优雅失败识别 `task store: failed to persist` 中毒签名并附 `--force` 风险提示（退出码不变）；cancel 消息 params.request_id 对齐游戏桥契约；编辑器侧 eval 超时回执增 `timeout_cause`（script_error/channel_lost/unknown）与 `game_ready_timeout`；ready 门槛 SendNow 要求 ready>0 且 scene_ready>0，gda:ready 增 scene_ready 字段并在场景入树后补发；编辑器启动窗（无场景根且启动 5000ms 内）create/play 失败改报 `startup_in_progress`（retryable）；capture 退化（≤8px/零尺寸视口）拒绝静默成功——2D 退化触发 3D 回退、均不可用报 `no_scene_open`/`viewport_degenerate`（有意收紧，旧行为 ok+占位图）；传输请求号按 (connection_id, request_id) 去重并以内部 id 改写保障并发路由（跨连接同 id 由拒转受理，60s 宽限不变）。详见 [changelog/2026-11-18-log.md](changelog/2026-11-18-log.md)。

- **T-09 描述诚实化与文档走查（零代码行为改动）**：game_script 描述增补执行上下文（@tool wrap、/root 临时节点、相对路径基准、call 后销毁、persist 容器、启动窗建议）；game_input 增补 hold 到期自动释放/窗口内读回/event duration_ms=0 不释放/_unhandled_input 说明；include_hash 改「排序节点路径集合 FNV-1a 结构哈希（非内容证明）」并删除 byte-level 字样；capture 补退化错误迁移说明并修正 timeout 上限文案 30000→25000。setup 参考离线走查零 not-found（`gda call ping` 改 canonical `gda call system_status`，ping 为注册弃用别名；live 复核待 e2e）；EN/ZH 五篇 references 同批同步，守卫同款正则 parity 自检 10/10 一致；wiki 八页同步（entry_runtime/core/tools_registry/overview/security_contract/conventions/cli/engine-behavior-checklist）。本轮未编译未测试，守卫由主代理统一执行。详见 [changelog/2026-11-18-log.md](changelog/2026-11-18-log.md)。

## 2026-11-17

- **文档批量优化（信噪比收口，零代码改动）**：范围 `docs/wiki/`（非 changelog）、根 `AGENTS.md`、五语 `README*.md`、`.agents/skills/`。[tests.md](tests.md) 数值核算总表重基线到当前实测（单元 589 / ctest 885 / 域工具 246（35 域）/ 类别 28 / 破坏类 7 声明者 + 3 豁免 / add_library 117），CLI 单测统一为 37 文件 348 项（325 pass + 23 skip，本轮实测复跑）；清理 0.3.2 授权移除后的文档残留（tool_base_design 执行链改 confirm 门、conventions 守卫表更新为 12 个 `.ts` 载体、core.md 删除已不存在的 `allow`/`auth_mode` 函数、engine-behavior-checklist 域 2 改确认门口径、roadmap 控制面二期标注 0.3.2 移除、入口注册类 5→4、mermaid 端口 9527→20000–29999）；同步 4 个技能（cpp-registration/thread-security-gate/gda-e2e-loop/domain-tool-authoring）；四语 README 删除与安全说明重复的 confirm 提示行；AGENTS.md 双登记条目按现行 cmake/sources 机制精确化。所有数值均先静态复算或实测核验再写入。详见 [changelog/2026-11-17-log.md](changelog/2026-11-17-log.md)。

- **GDA Game Jam 技能与 e2e 沙盒分流**：新增 `gda-game-develop` 创作向技能（原名 `gda-gamejam`），默认走比赛流程 `jam` → `jam create` → `examples/<theme_id>/<slug>-<hash8>`，创建后立即 `build` + `deploy`，收尾 `jam index`。`gda-e2e-loop` 恢复 Game Jam 之前的 RSI 基线（保留 `Q`/`S`、递归闭环与证据体系），只补固定沙盒 `examples/e2e`、每轮 `jam e2e --reset`、创建/重置后装插件、报告目录 `report/<YYYY-MM-DD_HH-MM>/` 与“只记录不修复”边界。新增 `jam e2e [--reset]`；`jam.json.kind=e2e` 的沙盒不进入自动发现、`used` 与 `index`；比赛流程不变。同步更新 `gda-e2e-loop` 的报告路径扫描。验证：`bun run typecheck` 通过，`bun test cli/tests` 37 文件 / 348 项（325 pass + 23 skip + 0 fail）。详见 [changelog/2026-11-17-log.md](changelog/2026-11-17-log.md)。

- **Game Jam 生成器 v2 与 e2e 抽题**：题库升为 `schema_version: 2`、50 条，新增 `organizer` / `event` / `edition` / `year` / `source_title` / `source_kind` / `rules_url` / `verified_at` / `tags` / `design_constraints`，`source_url` 必填，官方来源优先、历史主题允许归档；每条只记录真实的设计/内容层创意约束（时间、引擎、团队、提交平台、素材授权、AI 限制等不写入）；赛事模板由用户固定维护，当前模板不渲染创意约束，约束仅保留在题库与 `jam.json`。抽题时关键词与概念灵感各自随机抽 3–5 条并打乱；`jam` 只生成 `examples/<theme_id>/project/` intake，`jam create` 再复制为 `examples/<theme_id>/<slug>-<hash8>/`，写入 `jam.json`；作品说明文档完全按 `GAMEJAM.md` 的提交要求处理，技能不额外约束。新增 `jam list [--projects]`、`jam index`、`devtools/lib/jam_projects.ts` 递归发现与 intake 跳过；`gda-e2e-loop` 改为「抽题 → 读题 → 命名 → 创建 → 按模板准备作品说明文档 → 开发 → 索引」。验证：`bun run typecheck` 通过，`bun test cli/tests` 37 文件 / 345 项（322 pass + 23 skip + 0 fail），`jam --list` 50 条与 CLI 抽题/创建/索引冒烟通过。完整 e2e 需用户在 Godot 中打开最终项目，未声称跑通。详见 [changelog/2026-11-17-log.md](changelog/2026-11-17-log.md)。

## 2026-11-16

- **版本标记改为开发版 `0.3.4-dev`**：根 `VERSION` 与 `CLI_VERSION` 同步为 `0.3.4-dev`；CMake 取数字前缀 `0.3.4` 建 project，完整字符串写入 `GDA_VERSION`，`gda status` / `--version` / GCP 状态信息 均显示后缀；`version_sync_guard` 放行预发布后缀，技能资产重新生成；五语 README 安装钉改为 `develop`。递增规则写入 `AGENTS.md`：发布格式固定 `0.y.x`，默认只增 `x`；只有用户明确要求才增 `y`；未经许可不得去掉 `-dev` 或发布。release workflow 的 tag 校验会阻止带后缀发布。

- **工具面压缩收口（T-25 文档）**：catalog 459→**252**（246 域 + 5 元 + `system_status`）、生产别名 **325**、schema **235/17**、能力矩阵 561 行 mapped 315 / missing 0；35 个域文件（新增 Image、Mesh）。重写 [overview.md](overview.md) 工具面与 [modules/tools_ops_a.md](modules/tools_ops_a.md) / [modules/tools_ops_b.md](modules/tools_ops_b.md)（按 canonical action 工具列表，旧名只留别名列与迁移说明），[tool_surface_baseline.md](tool_surface_baseline.md) 改为最终 252 基线，新增 [changelog/2026-11-16-log.md](changelog/2026-11-16-log.md) 压缩段；五语 README 的 badge/描述改为 252 并换用 canonical 示例名，非 EN/ZH 版标注以 EN 为准。旧名残留与相对链接已自查；本轮未编译、未测试，真实引擎 e2e 留待 T-26。详见 [changelog/2026-11-16-log.md](changelog/2026-11-16-log.md)。

- **示例工程退场（devtools 目标解耦）**：删除五语 README 的 `examples/` 素材声明；`deploy`/`clean` 改为可重复 `--project <dir>`（省略时自动发现 `examples/*`），`package` 默认从本机构建产物打包并新增 `--preset debug|release`；release workflow 直接从 `build/release/` 上传平台库；[gda-e2e-loop](../../.agents/skills/gda-e2e-loop/SKILL.md) 扩展为任意 Godot 工程路径。验证：typecheck、临时工程 deploy/clean 冒烟、`package --preset debug`、4 个守卫 6/6 通过。详见 [changelog/2026-11-16-log.md](changelog/2026-11-16-log.md)。
