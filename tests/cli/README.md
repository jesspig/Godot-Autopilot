# CLI 契约黄金对比

本目录是 CLI 契约的采集与对比工具，服务于 SPEC 的 AC-01 / AC-02 / AC-03 / AC-15。

## 组成

- `golden_env.ts` — 采集与对比共用的隔离环境：临时根目录 + 固定环境变量集合，禁止继承宿主 PATH 与其他可变变量。
- `golden_normalize.ts` — 归一化规则（唯一实现），夹具里不出现宿主专属字节。
- `golden_capture.ts` — 用迁移期 TS 版 `gda` 采集全部用例。
- `golden_compare.ts` — 用任意 `gda` 二进制重跑同一批用例并逐字节比对。

## 采集

```
bun tests/cli/golden_capture.ts
bun tests/cli/golden_capture.ts --out .handoff/cli-cpp-rewrite/evidence/T-01/run-a
```

产出 `tests/data/cli_golden/manifest.json`（清单与覆盖事实）与 `tests/data/cli_golden/golden.jsonl`（逐用例字节）。

用例族：

| kind | 覆盖 | 数量来源 |
| --- | --- | --- |
| `command.help` | 112 条命令的 `--help` | `gda commands --json` 全量 |
| `command.base` | 除不安全命令外的命令最小合法 argv | 同上减去跳过表 |
| `group.help` | 20 个命令组的 `--help` | manifest `groups` |
| `top.level` | 21 个顶层入口的 `--help` | 单级别名 + `batch` |
| `error.path` | 错误路径（无实例 / 未知命令 / 缺位置参数 / 非法 flag / `--port` 退役 / 非法 `--format`） | 固定清单 |
| `variant.pretty` / `variant.raw` | `--pretty` 与 `--raw` 输出形态 | 代表命令子集 |

## 对比

```
bun tests/cli/golden_compare.ts --exe build/debug/gda-cpp
bun tests/cli/golden_compare.ts --filter "^cmd\.editor\.status\." --report .handoff/cli-cpp-rewrite/evidence/T-01/compare.json
```

退出码：0 表示零差异，1 表示存在差异，2 表示用法或环境错误。

## 隔离环境

采集与对比都在一次性临时根目录内执行，`cwd` 为空目录、`PATH` 只指向该根目录下的空 `bin`、`HOME`/`APPDATA`/`TEMP` 与三个 `GODOT_AUTOPILOT_*` 覆盖变量全部落在根目录内。因此命令看到的“系统”是固定的：无 Godot、无实例、无缓存。

## 归一化规则

夹具先用隔离根目录替换为 `<ROOT>`，再替换其余宿主机绝对路径为 `<ABS_PATH>`，再替换 ISO-8601 时间戳为 `<TIMESTAMP>`、13 位毫秒时间戳为 `<EPOCH_MS>`。规则的单一实现在 `golden_normalize.ts`，`manifest.json` 的 `normalization` 字段同步记录。

新增规则时必须能逐字解释“被替换的字节为什么不可能稳定”，并在同一提交内更新本表。

## 已知跳过与延后

- `docs.class` / `docs.member` / `docs.search` / `docs.sync`：触发引擎文档同步，属网络长任务。
- `editor.start` / `project.open`：会拉起真实 Godot 进程。
- `err.confirmation-required`：确认语义在实例解析之后求值，离线无实例时先返回传输失败，由 T-17 用 mock IPC 会话补采。
