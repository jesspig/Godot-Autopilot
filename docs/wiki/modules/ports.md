---
type: 模块文档
title: 端口与实例登记
description: GCP 原生 IPC 端点、per-instance 登记结构、CLI 侧寻址链与两套注册表、环回绑定、鉴权帧与传输线程退出契约
tags:
  - 模块
  - 端口
  - 实例登记
  - 发现链
timestamp: "2026-12-03T12:00:00+08:00"
resource:
  - src/core/transport/port_recovery.hpp
  - src/core/server_context.cpp
  - src/core/storage/instance_registry.cpp
  - src/core/storage/project_store.cpp
  - src/core/transport/transport_lifecycle.hpp
  - src/core/storage/gda_home.cpp
  - cli/src/target.ts
  - cli/src/instances.ts
---

# 端口与实例登记

> 审计日期：2026-12-03（本轮增量同步：GCP 原生 IPC 帧/鉴权契约、per-instance 登记、退役端口选择器的拒绝口径；数值以 [测试体系](../tests.md)「数值核算总表」为准）

## 端点模型：原生 IPC 而非端口覆盖

插件的控制面只有 GCP 原生 IPC：4 字节大端长度前缀 + UTF-8 JSON 帧，单帧上限 4 MiB，帧体见 `src/core/protocol/gcp_envelope.hpp`，实现见 `src/core/transport/ipc_transport.cpp`、`src/core/transport/ipc_framing.cpp`、`src/core/transport/ipc_endpoint.cpp`。

- Windows 走 loopback TCP：绑定 `127.0.0.1:0`，实际端口由 OS 分配；POSIX 走 AF_UNIX socket。端点只从 `ipc_transport` 与 per-instance 登记读取，不是可配置端口。
- `ServerContext` 的 `host_` 固定为 `127.0.0.1`，`port_ = GDA_DEFAULT_PORT`（9527）；非环回绑定在 `start()` 被拒绝。
- `GODOT_AUTOPILOT_PORT` / `GODOT_AUTOPILOT_HOST` 只被检测并拒绝：`legacy_transport_env_refusal()` 返回 `transport_env_refused`，CLI 侧 `rejectLegacyTransportEnv` 给出用法错误。它们不再覆盖端口、不再触发随机分配；`--port` 也已被 `RETIRED_FLAGS` 与 `rejectPortSelector` 拒绝。
- 监听、可信客户端与帧大小边界见 [T0 安全边界与并发契约](../security_contract.md) §2。

## 原生帧与鉴权

- 首帧为 `{v:1,kind:"auth",id,params:{gda_token}}`，插件回 `auth_response`；后续请求为 `{v:1,kind:"request",id,instance_id,method,params:[{key,value,typed_value?}],trace,deadline_ms}`。
- 现役方法：`hello`、`capabilities.get`、`catalog.list`、`catalog.search`、`catalog.describe`、`call.start`、`call.get`、`events.subscribe`、`events.resume`。工具调用由 `call.start` 提交、`call.get` 取回任务结果。
- 令牌经 `api_token::generate_token()` 生成 32 字节随机值的十六进制，只写入 per-instance 记录的 `endpoints.ipc.token`，不写日志、不写 trace、不签发令牌文件。
- 显式 `--socket` 时 CLI 从该 socket 直连；连接失败仅在请求尚未写出时回退到登记的其它端点，**请求一旦写出即不重发**。

## 实例登记

插件每次成功启动 IPC 传输后写一条 per-instance 登记，供 CLI 发现链使用。目录布局见 [核心模块](core.md)。

### 存储位置

实例登记只有工程级文件，没有全局汇总索引：

| 内容 | 路径 |
|---|---|
| 单实例记录 | `<gda_home>/projects/<项目名>-<路径哈希前 8 位>/instances/<实例 ID>.json` |

- `<项目名>` 取工程路径目录名（非法字符替换、截断 40 字符），`<路径哈希前 8 位>` 为归一化工程路径 FNV-1a 十六进制摘要前 8 位——同名工程靠哈希区分。
- 实例 ID 形如 `gda-<哈希 8 位>-<进程号>-<启动毫秒时间戳>`，同一工程多次启动互不覆盖。
- 读取失败或格式非法的条目跳过并记 Warning，不阻断其余条目。

### 单实例记录结构

```json
{
  "instance_id": "gda-1a2b3c4d-12345-1760000000000",
  "port": 9527,
  "pid": 12345,
  "project_path": "C:/path/to/project",
  "endpoints": {
    "ipc": {
      "kind": "unix",
      "path": "<集中根>/run/<工程名>-<哈希>.sock",
      "token": "<IPC 令牌>",
      "protocol": "gcp-native",
      "framing": "length-prefixed-json",
      "auth": "token",
      "version": 1,
      "dev": 0,
      "ino": 0,
      "pid": 12345,
      "created_at": 1760000000000
    }
  },
  "gda_home": "C:/Users/<user>",
  "started_at": 1760000000000,
  "version": "0.3.7-dev"
}
```

关键字段语义：

- `endpoints.ipc` 含 `kind` 与 `path`（AF_UNIX）或 `host`+`port`（loopback TCP），以及令牌、`protocol="gcp-native"`、`framing="length-prefixed-json"`、`auth="token"`、`version=1` 与 `dev`/`ino`/`pid`/`created_at` 身份字段。
- `gda_home` 记录本次实例解析出的集中根，便于排查多用户 / 多 HOME 分叉。
- 写入经 `write_file_atomically()`（唯一临时路径 + rename，失败保留旧目标，POSIX 下 chmod 0600）；目录不可写或磁盘满时该实例对 CLI 不可见，但 IPC 传输本身照常运行。

## 同一工程的多实例：默认拒绝

插件启动早期（绑定 IPC 之前）检查同一工程是否已有存活实例：进程存活（Windows `OpenProcess` + `GetExitCodeProcess`；POSIX `kill(pid, 0)`）与端点占用两条同时成立才算冲突；陈旧登记不误判。命中即拒绝启动、不写登记，并给出含 pid 与端点、不含令牌的提示（`src/core/storage/instance_guard.cpp` 的 `conflict_message`）。`GODOT_AUTOPILOT_ALLOW_MULTI_INSTANCE=1` 可显式豁免；豁免不能消除 Godot 侧 GDExtension 临时副本加载机制的风险。

## CLI 侧的发现链

目标解析（`cli/src/target.ts`）按以下优先级，每一级记录 `source` 与 `chain`：

| 优先级 | 来源 | `chain` | 行为 |
|---|---|---|---|
| 1 | `--id` | `id` | CLI 本地注册表按实例 ID 查找，须进程存活 |
| 2 | `--socket` | `socket` | 显式 IPC socket 路径，直连插件端点 |
| 3 | `--project` / cwd + plugin-index | `plugin-index` | `readPluginInstanceIndex` 遍历 `<gda_home>/projects/*/instances/*.json`，按 `project_path` 匹配 |
| 4 | `--project` / cwd + cli-registry | `cli-registry` | CLI 本地 `cli-instances.json` 按工程路径找存活实例 |

`--port` 与 `GODOT_AUTOPILOT_PORT` 已退役：出现即报用法错误。连接失败时错误信息携带命中的来源与链位，便于回溯。

### 存活校验的两级

轻量（默认）只做端点可达探测；严格级再加一次身份确认，可识别「端点被其它服务占用」的假阳性。它只确认对方在应答，不校验协议内容；协议身份由 IPC 鉴权帧确认。

### 两套注册表的分工

| 注册表 | 位置 | 记录者 | 用途 |
|---|---|---|---|
| CLI 本地注册表 | `<集中根>/cli/cli-instances.json`（state dir 可由 `GODOT_AUTOPILOT_CLI_HOME` 覆写） | `gda start` | CLI 自己拉起的编辑器实例；`CLI_REGISTRY_FILE` 定义于 `cli/src/registry.ts` |
| 插件 per-instance 文件 | `<gda_home>/projects/*/instances/*.json` | 插件 `InstanceRegistry::write` | 所有在跑的插件实例，含 IPC 端点与令牌 |

CLI 读插件侧登记的实现是 `readPluginInstanceIndex`（`cli/src/instances.ts`），只遍历 `projects/*/instances/*.json`，不读全局汇总文件。CLI 本地注册表的读-改-写纳入 `withRegistryLock()`；`gda stop` 还先做端点存活二次确认，身份不符时回退按 pid 停止并告警。

## 与 CLI 控制面的关系

CLI 不提供本地代理端口；历史控制面命令与插件 REST 面的口径只保留在 [changelog](../changelog/2026-10-23-log.md)。当前 CLI 只通过 GCP 原生 IPC 连接插件，工具发现与调用见 [CLI 载体](cli.md) 与 [工具注册表](tools_registry.md)。

## 已知限制

- **端点不是固定端口**：loopback TCP 端口由 OS 分配，POSIX 用 AF_UNIX；客户端必须先读实例登记或 `--id` / `--socket`，不能假定端口。
- **登记是单点文件**：per-instance 文件写入失败会让该实例对 CLI 不可见，但 IPC 传输照常运行；丢失登记需重启实例重新签发令牌。
- **CLI 集中根解析比插件简单**：CLI 为两级、插件为四级（见 [核心模块](core.md)「集中根解析」），覆写或异常 HOME 环境下两者可能分叉；这是分工不同而非校验缺失。

### 异常退出后的登记残留

编辑器崩溃或被强杀时 per-instance 文件可能残留。下一次启动由 `src/core/transport/port_recovery.hpp` 甄别：同工程路径归一后比较，按 pid 判活；进程已死的登记文件直接清理并记日志，进程仍存活的保留并在绑定失败时给出含实例 ID / pid / 端点、不含令牌的提示。提示不夺端口，需要先结束该进程。

### 传输层工作线程的退出契约

线程退出契约由 `src/core/transport/transport_lifecycle.hpp` 的纯逻辑判定：关闭标志置位后不再取新任务；正常停止按 `GDA_RESPONSE_GRACE_MS`（2 秒）有界等待，超时任务挂起；退出流程在停服后做一次短预算收割，把挂起线程在卸载前 join；超时上限按路由处理器的剩余预算控制。正常退出因「关队列 → 关本机传输 → 停传输」先唤醒在途处理器，通常在百毫秒量级。

## 相关页面

- [核心模块](core.md) —— 集中根与工程级存储布局
- [CLI 载体](cli.md) —— 命令参考、寻址链与 IPC 通道
- [工具注册表](tools_registry.md) —— 工具面与 dispatch 预算
- [T0 安全边界与并发契约](../security_contract.md) —— 环回绑定与鉴权
- [测试体系](../tests.md) —— 数值核算总表