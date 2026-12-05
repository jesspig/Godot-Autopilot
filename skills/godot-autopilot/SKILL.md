---
name: godot-autopilot
description: "Entry skill for Godot Autopilot (GDA): probe, discover tools, call with confirmation, change-observe-verify. Use when driving Godot via gda; load only the matching reference."
---

# Godot Autopilot

Godot Autopilot (GDA) exposes a running Godot editor through one local `gda` CLI. Every operation is a CLI command that prints a JSON envelope. Load only the reference matching the task; do not load them all.

## Start here

```bash
gda ping
gda status --format json
gda commands --json
```

`gda ping` proves the control plane is reachable; `gda status --format json` is the connection record; `gda commands --json` is the authoritative command and flag list. Never invent a command that is not in it.

## Discover tools, never guess

Tool names and counts change with the CLI. Discover first, then read the schema before the first call.

```bash
gda tool list
gda tool search <query>
gda tool describe <tool>
gda tool call <tool> --args '<json>'
```

List the canonical catalog, search by object before adding a verb, and read the schema before the first call. A remembered name may be a legacy alias; resolve it with describe/search and prefer the canonical name. Try synonyms before concluding a tool is missing. Details in `references/tools.md`.

## Engine documentation

Never write an unfamiliar engine API from memory:

```bash
gda docs search <query>
gda docs class <name> --member <text>
```

`gda docs status` shows the resolved engine and cache; `gda docs sync` refreshes it. Pass `--godot` when the project pin and the binary differ.

## Confirmation and safety

High-risk effects return `confirmation_required` with a summary instead of executing. Review it, then re-run the same command with `--confirm`. A missing `--confirm` in a non-interactive session stops the command without sending anything.

```bash
gda tool call <tool> --args '<json>' --confirm
```

- High-risk classes (`destructive`, `process`, `code_execute`, `game_runtime`) are stop-and-review signals.
- Review the summary, confirm each item individually, read the target back after writes, and do not resend a side-effecting call when the result is unknown. Details in `references/safety.md`.

## Watch the engine and recover

```bash
gda doctor
gda job
```

`gda doctor` diagnoses the environment; `gda doctor run --offline --ci` gives a stable machine-readable report. Long calls return a job id: track it with `gda job list`, `gda job wait`, `gda job status` and `gda job cancel`. Read logs with `gda logs editor`, `gda logs game`, `gda logs plugin` or `gda logs cli`. See `references/cli.md` and `references/debugging.md`.

## Change / observe / verify

1. Change the project with a CLI command or tool call.
2. Observe with a read-back, a capture, or logs.
3. Diagnose, fix, and observe again until the result matches intent.
4. Validate with the relevant test, debug or verify command before declaring success.

## Task routing

| Task | Reference | First move |
|---|---|---|
| Install, connect, skills, plugin | `references/setup.md` | `gda doctor run --offline --ci` |
| CLI syntax, envelope, args-file, jobs | `references/cli.md` | `gda commands --json` |
| Confirmation and error recovery | `references/safety.md` | `gda tool describe <tool>` |
| Offline and air-gapped use | `references/offline.md` | `gda doctor run --offline` |
| Tool discovery and aliases | `references/tools.md` | `gda tool search <query>` |
| Scenes, nodes, properties, signals | `references/scene.md` | `gda scene tree` |
| GDScript create, patch, run, reload | `references/scripting.md` | `gda script list` |
| Resources, import, rename, UID | `references/resources.md` | `gda resource inspect --path <path>` |
| Run game, input, capture, logs | `references/runtime.md` | `gda game status` |
| Debug, trace, report | `references/debugging.md` | `gda debug status` |
| Tests and runs | `references/testing.md` | `gda test list` |
| Long jobs and recovery | `references/workflows.md` | `gda job list` |
| TileMap, animation, audio, UI | `references/content.md` | `gda tool search <query>` |
| C# build loop | `references/csharp.md` | `gda doctor run --ci` |
| Servers, RIDs, physics, navigation | `references/servers.md` | `gda tool search <query>` |
