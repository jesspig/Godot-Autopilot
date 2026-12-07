# Godot Autopilot

[![许可证](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![最新版本](https://img.shields.io/github/v/release/jesspig/Godot-Autopilot)](https://github.com/jesspig/Godot-Autopilot/releases)
[![构建状态](https://github.com/jesspig/Godot-Autopilot/actions/workflows/ci.yml/badge.svg)](https://github.com/jesspig/Godot-Autopilot/actions)
[![发布工作流](https://github.com/jesspig/Godot-Autopilot/actions/workflows/release.yml/badge.svg)](https://github.com/jesspig/Godot-Autopilot/actions/workflows/release.yml)
![Godot版本](https://img.shields.io/badge/Godot-4.7%2B-478CBF?logo=godotengine&logoColor=white)
![支持平台](https://img.shields.io/badge/platform-Windows%7CLinux%7CmacOS-lightgrey)
[![CLI](https://img.shields.io/badge/CLI-gda-原生-blue)](docs/wiki/modules/cli.md)

> **让 AI 代理在编辑器里帮你搭场景、试玩和排错。**

[English](README.md) | **简体中文** | [繁體中文](README.zh-TW.md) | [日本語](README.ja.md) | [한국어](README.ko.md)

Godot Autopilot（GDA）是运行在 Godot 编辑器内的 **GDExtension 插件**，通过单一本地 `gda` CLI 把实时工程暴露给 AI 代理。代理直接在引擎层操作——场景与节点、属性、脚本、资源、物理、渲染、音频、导航以及运行中的游戏——而不是只靠模拟点击界面。无需配置协议或端点：插件在本地登记工程，图形界面编辑器打开期间 CLI 即可发现。没有桥接进程、没有 HTTP 服务，也不用把报错复制到聊天框。

![Demo 001](assets/demo-001.gif)

## 为什么用 GDA

- **引擎级控制，不依赖脆弱的 UI 自动化。** 通过原生 API 编辑场景与节点、修改属性、管理资源与脚本、检查编辑器状态。
- **试玩并调试运行中的游戏。** 发送输入、截图、执行 GDScript 求值、读取游戏进程日志。
- **零客户端配置。** 插件在本地登记工程，单一本地 `gda` CLI 自动发现；无需配置端口、协议、端点或服务器。
- **默认安全。** 仅环回/Unix socket、实例令牌认证、高风险工具 `--confirm`、日志脱敏、导出期拦截。
- **为代理而设计。** 用 `gda tool list` 发现工具、离线查询引擎文档、用 `gda tool call` 调用，结果为 JSON 信封；内置技能书；支持 Claude Code、Cursor、Codex、OpenCode、Copilot 及任何能执行 CLI 的代理。

## 快速开始

需要 **Godot 4.7+**，并使用图形界面编辑器。

1. **安装**——在 Godot 工程根目录运行一键脚本；手动安装与源码构建见 [INSTALL.md](INSTALL.md)。
   - macOS/Linux：

     ```bash
     curl -fsSL https://raw.githubusercontent.com/jesspig/Godot-Autopilot/master/scripts/install.sh \
       | bash -s -- --project "$PWD" --skills
     ```

   - Windows PowerShell：

     ```powershell
     & ([scriptblock]::Create((irm https://raw.githubusercontent.com/jesspig/Godot-Autopilot/master/scripts/install.ps1))) `
       -Project (Get-Location).Path -Skills
     ```

   脚本会安装 `gda` CLI、识别 `project.godot`、安装插件，并按需安装技能书。
2. **打开项目**——在图形界面编辑器会话中，插件会登记工程并启动本地 IPC 端点（Windows 为环回 TCP，POSIX 为 Unix socket）。无头/命令行编辑器会话不会暴露工程。
3. **通过 CLI 连接**——运行 `gda ping` 与 `gda status --format json` 确认工程在线。无需端口或客户端配置；每条命令都输出 JSON 信封。见 [CLI 参考](docs/wiki/modules/cli.md)。
4. **提需求**——比如“创建一个能跑能跳的玩家角色，试玩一下并修掉看着不对的地方”。

## 安全说明

插件只监听环回地址或本地 Unix socket；每个连接都用实例令牌认证，非本机地址一律拒绝。没有 HTTP 服务。高风险工具（`destructive`、`process`、`code_execute`、`game_runtime`）需要 `--confirm`，且没有全局白名单。日志与 trace 默认脱敏，编辑器导出期间拒绝工具调用。详见 [安全契约](docs/wiki/security_contract.md)。

## 文档

- [INSTALL.md](INSTALL.md)——安装、Release 手动安装与源码构建。
- [docs/wiki/](docs/wiki/index.md)——架构、模块、测试与约定。
- [CLI 参考](docs/wiki/modules/cli.md)——命令、信封与退出码。
- [工具面](docs/wiki/tool_surface_baseline.md)——工具、别名与 schema。
- [技能](docs/wiki/modules/skills.md)——内置技能书与 `gda install skills`。

## 开发

插件用 CMake 基于 godot-cpp 构建，CLI 是用 CMake 构建的单一 C++17 二进制（`--target gda_cli`）。使用仓库 devtools 构建、测试与打包；见 [docs/wiki/build.md](docs/wiki/build.md) 与 [tests/README.md](tests/README.md)。面向代理的仓库规则见 [AGENTS.md](AGENTS.md)。

## 许可证

MIT
