# Godot Autopilot

[![License](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![Release](https://img.shields.io/github/v/release/jesspig/Godot-Autopilot)](https://github.com/jesspig/Godot-Autopilot/releases)
[![Build](https://github.com/jesspig/Godot-Autopilot/actions/workflows/ci.yml/badge.svg)](https://github.com/jesspig/Godot-Autopilot/actions)
[![Release workflow](https://github.com/jesspig/Godot-Autopilot/actions/workflows/release.yml/badge.svg)](https://github.com/jesspig/Godot-Autopilot/actions/workflows/release.yml)
![Godot](https://img.shields.io/badge/Godot-4.7%2B-478CBF?logo=godotengine&logoColor=white)
![Platform](https://img.shields.io/badge/platform-Windows%7CLinux%7CmacOS-lightgrey)
[![CLI](https://img.shields.io/badge/CLI-gda-native-blue)](docs/wiki/modules/cli.md)
![Tools](https://img.shields.io/badge/tools-251-brightgreen)

> **Let an AI agent build, playtest, and debug your Godot game — from inside the editor.**

**English** | [简体中文](README.zh-CN.md) | [繁體中文](README.zh-TW.md) | [日本語](README.ja.md) | [한국어](README.ko.md)

Godot Autopilot (GDA) is a plugin that lives **inside the Godot editor** and exposes a running project through one local `gda` CLI. There is no protocol or endpoint to configure: your AI coding assistant (Claude Code, Cursor, Codex, OpenCode, …) operates the project the way you do by running CLI commands — builds scenes, tweaks properties, runs the game, presses buttons, takes screenshots, and reads logs — then iterates on what it sees. No bridge process and no copy-pasting errors into chat. A graphical editor session makes the project available when it opens and withdraws it when it closes.

![Demo 001](assets/demo-001.gif)

**251 tools** cover the editor-to-game loop: 247 domain tools, 3 meta tools, and `system_status` (the exact count changes between versions; ask the agent to check with `gda tool list`). 317 deprecated tool-name aliases stay resolvable with `gda tool describe` and callable with `gda tool call` until 0.6.0 (names still exposed as real tools win). Skill books (**24 Markdown files: 1 entry card + 23 references/recipes**) teach the CLI calling protocol. References: [tool surface](docs/wiki/tool_surface_baseline.md), [skills](docs/wiki/modules/skills.md), [CLI](docs/wiki/modules/cli.md).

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
2. **Open your project** — in a graphical editor session the plugin registers the project with the CLI automatically and starts a local IPC endpoint (loopback TCP or a Unix socket) with a token. The registration may also carry a legacy port field, but no HTTP service listens on it. Headless/cmdline editor sessions do not make the project available.
3. **Connect through the CLI** — run `gda ping` and `gda status --format json`; the JSON record confirms the live project and its `ipc_kind`; the full endpoint lives in the per-instance registration file under `<gda_home>/projects/<project>/instances/*.json` (`endpoints.ipc`). No client configuration or port number is needed: every operation is a `gda` command that prints a JSON envelope. Claude Code, Codex, Cursor, OpenCode, and Copilot can all drive the CLI.
4. **Ask for something** — e.g. “create a player character that can run and jump, then playtest it and fix what looks wrong.”

## Safety notes

The CLI only reaches a loopback IPC endpoint discovered from the local registration and refuses non-local addresses; there is no HTTP port service. High-risk tools (`destructive`, `process`, `code_execute`, `game_runtime`) require `--confirm` — there is no global allow list. CLI exit codes are seven-valued: `0` success, `1` tool failure, `2` transport/environment failure, `3` usage error, `4` confirmation required, `5` user declined, `130` interrupted (`gda --help`). Details: [docs/wiki/security_contract.md](docs/wiki/security_contract.md).

## Documentation

- [INSTALL.md](INSTALL.md) — one-click script, manual release install, source build, and agent instructions.
- [docs/wiki/index.md](docs/wiki/index.md) — project knowledge base: architecture, modules, tests, and conventions.
- [docs/wiki/tool_surface_baseline.md](docs/wiki/tool_surface_baseline.md) — tool surface, aliases, schema and capability baselines.
- [docs/wiki/build.md](docs/wiki/build.md) — build, deploy, and package.
- [docs/wiki/modules/cli.md](docs/wiki/modules/cli.md) — full CLI reference.
- [docs/wiki/modules/skills.md](docs/wiki/modules/skills.md) — skill books and `gda install skills`.
- [tests/README.md](tests/README.md) — test layout and commands.

## License

MIT
