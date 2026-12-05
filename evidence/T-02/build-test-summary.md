# T-02 构建与测试证据摘要

- `cmake --preset debug`：退出码 0，configure/generate 成功。
- `cmake --build --preset debug`：退出码 0，全部目标构建/链接成功。
- `ctest --preset debug`：退出码 0，1329/1329 通过（1 项 Disabled 未运行：GcpDispatcherTest.EventsResumeTruncatesUnderHardBackpressure）；Total Test time 518.24s。证据 ctest-final-6.txt。
- `bun test --timeout 20000 cli/tests`：568 pass / 22 skip / 0 fail（590 tests，6898 expect calls）；证据 cli-final-9.log（已清理，数字见本摘要）。
- `ctest -R "InstanceGuardTest|SerializedRecordHasNoTopLevelPortFields|comment_guard|source_manifest_guard|wiki_guard"`：22/22 通过。
- `git grep http_transport -- src cli cmake tests docs CMakeLists.txt`：零命中。

## ctest 超时基础设施说明

ctest 注册 cli_unit 时机器负载高导致 bun 默认 5000ms 用例超时；在 tests/CMakeLists.txt 的 cli_unit 命令加 `--timeout 20000`、ctest TIMEOUT 900s（测试基础设施调整，不改生产语义）。单独重跑 `ctest -R '^cli_unit$'` 通过 288.18s；最终全量 ctest 1329/1329 通过。

## 字段口径

AC-02「登记文件无 port 字段」按顶层 `port` / `port_source` 删除解释；`endpoints.ipc.port` 为 Windows TCP 环回 IPC 端点坐标，不是虚构控制端口。`gda status --json` 的 `data.port` / `data.port_source` 是诊断字段，保留但仅反映 IPC TCP 端点或空值（见 status-empty-clean.txt）。

## 实测 schema

- `gda status --json` 无实例：exit 2，schema_version=1，error.code=TOOL_FAILURE。
- `gda list` 无实例：exit 0，data=[]。
