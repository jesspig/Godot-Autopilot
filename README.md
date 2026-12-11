# Godot Autopilot

[![License](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![Release](https://img.shields.io/github/v/release/jesspig/Godot-Autopilot)](https://github.com/jesspig/Godot-Autopilot/releases)
[![Build](https://github.com/jesspig/Godot-Autopilot/actions/workflows/ci.yml/badge.svg)](https://github.com/jesspig/Godot-Autopilot/actions)
[![Release workflow](https://github.com/jesspig/Godot-Autopilot/actions/workflows/release.yml/badge.svg)](https://github.com/jesspig/Godot-Autopilot/actions/workflows/release.yml)
![Godot](https://img.shields.io/badge/Godot-4.7%2B-478CBF?logo=godotengine&logoColor=white)
![Platform](https://img.shields.io/badge/platform-Windows%7CLinux%7CmacOS-lightgrey)
[![CLI](https://img.shields.io/badge/CLI-gda-native-blue)](docs/wiki/modules/cli.md)

> **Let an AI agent build, playtest, and debug your Godot game — from inside the editor.**

**English** | [简体中文](README.zh-CN.md) | [繁體中文](README.zh-TW.md) | [日本語](README.ja.md) | [한국어](README.ko.md)

Godot Autopilot (GDA) is a **GDExtension plugin** that runs inside the Godot editor and exposes the live project to an AI agent through a single local `gda` CLI. The agent works at the engine level — scenes and nodes, properties, scripts, resources, physics, rendering, audio, navigation, and the running game — rather than only through UI automation. There is no protocol or endpoint to configure: the plugin registers the project locally, and the CLI discovers it while a graphical editor session is open. No bridge process, no HTTP server, and no copy-pasting errors into chat.

![Demo 001](assets/demo-001.gif)

## Why GDA

- **Engine-level control, not brittle UI automation.** Edit scenes and nodes, change properties, manage resources and scripts, and inspect editor state through native APIs.
- **Playtest and debug the running game.** Send input, capture screenshots, evaluate GDScript, and read logs from the game process.
- **Zero client setup.** The plugin registers the project locally and a single `gda` CLI discovers it. No port, protocol, endpoint, or server to configure.
- **Safe by default.** Loopback/Unix-socket only, per-instance token auth, `--confirm` for high-risk tools, desensitized logs, and an export guard.
- **Agent-ready.** Discover tools with `gda tool list`, query engine docs offline, call tools with `gda tool call`, and read JSON envelopes. Bundled skill books teach the protocol. Works with Claude Code, Cursor, Codex, OpenCode, Copilot, and any CLI-capable agent.

## Quick start

Requires **Godot 4.7+** and a graphical editor session.

1. **Install** — run the one-click script from your Godot project root, or follow [INSTALL.md](INSTALL.md) for the manual release and source-build paths.
   - macOS/Linux:

     ```bash
     curl -fsSL https://raw.githubusercontent.com/jesspig/Godot-Autopilot/master/scripts/install.sh \
       | bash -s -- --project "$PWD" --skills
     ```

   - Windows PowerShell:

     ```powershell
     & ([scriptblock]::Create((irm https://raw.githubusercontent.com/jesspig/Godot-Autopilot/master/scripts/install.ps1))) `
       -Project (Get-Location).Path -Skills
     ```

   The script installs the `gda` CLI, detects `project.godot`, installs the plugin, and optionally installs skill books.
2. **Open your project** — in a graphical editor session the plugin registers the project and starts a local IPC endpoint (loopback TCP on Windows, Unix socket on POSIX). Headless/cmdline editor sessions do not expose the project.
3. **Connect through the CLI** — run `gda ping` and `gda status --format json` to confirm the live project. No port or client configuration is needed; every command prints a JSON envelope. See the [CLI reference](docs/wiki/modules/cli.md).
4. **Ask for something** — e.g. “create a player character that can run and jump, then playtest it and fix what looks wrong.”

## Safety notes

The plugin listens only on loopback or a local Unix socket; each connection authenticates with a per-instance token, and non-local addresses are refused. There is no HTTP service. High-risk tools (`destructive`, `process`, `code_execute`, `game_runtime`) require `--confirm`, and there is no global allow list. Logs and traces are desensitized by default, and tool calls are rejected while the editor is exporting. See the [security contract](docs/wiki/security_contract.md).

## Documentation

- Pinned source ref: github:jesspig/Godot-Autopilot#0.3.8 — install the matching `gda` release binary from that tag, or build from source; see [INSTALL.md](INSTALL.md).
- [INSTALL.md](INSTALL.md) — install, manual release, and source build.
- [docs/wiki/](docs/wiki/index.md) — architecture, modules, tests, and conventions.
- [CLI reference](docs/wiki/modules/cli.md) — commands, envelopes, and exit codes.
- [Tool surface](docs/wiki/tool_surface_baseline.md) — tools, aliases, and schemas.
- [Skills](docs/wiki/modules/skills.md) — bundled skill books and `gda install skills`.

## Development

The plugin builds with CMake against godot-cpp; the CLI is a single C++17 binary built with CMake (`--target gda_cli`). Build, test, and package with the repo devtools; see [docs/wiki/build.md](docs/wiki/build.md) and [tests/README.md](tests/README.md). Agent-facing repository rules are in [AGENTS.md](AGENTS.md).

## License

MIT
