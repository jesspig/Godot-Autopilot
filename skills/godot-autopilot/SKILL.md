---
name: godot-autopilot
description: "Entry skill for Godot Autopilot (GDA): probe the connection, discover commands and tools, enforce the confirmation gate, and route to a domain skill. Use when driving Godot through gda, checking connectivity, discovering commands or tools, installing skills/plugins, or confirming high-risk calls; not for scene/script authoring, runtime debugging, or the end-to-end loop (use gda-scene-script, gda-runtime-debug, gda-e2e-loop)."
---

# Godot Autopilot

Godot Autopilot (GDA) exposes a running Godot editor through one local `gda` CLI. Every operation is a CLI command that prints a JSON envelope. This entry only covers connection, discovery, safety, and routing; domain details live in the matching skill.

## Start here

```bash
gda ping
gda status --format json
gda commands --json
```

`gda ping` proves the control plane is reachable; `gda status --format json` is the connection record; `gda commands --json` is the authoritative command and flag list. Never write a command you have not seen in it.

```bash
gda tool list
gda tool search <query>
gda tool describe <tool>
gda tool call <tool> --args '<json>'
```

List the canonical catalog, search by object, and read the schema before the first call. A remembered name may be a legacy alias; resolve it with search/describe and prefer the canonical name. Tool syntax and alias rules belong to `gda-tooling-cli`.

## Engine documentation

Never write an unfamiliar engine API from memory: `gda docs search <query>` and `gda docs class <name> --member <text>`. `gda docs status` shows the resolved engine and cache; `gda docs sync` refreshes it. Pass `--godot` when the project pin and the binary differ.

## Confirmation and safety

High-risk effects return `confirmation_required` with a summary instead of executing. Review the summary, then re-run the same command with `--confirm`. High-risk classes are `destructive`, `process`, `code_execute`, and `game_runtime`. Review each item individually, read the target back after writes, and do not resend a side-effecting call when the result is unknown. Never bypass the gate with an alias or another tool.

## Routing

| Task | Skill |
| --- | --- |
| CLI syntax, envelope, args-file, jobs, tool discovery and aliases, offline mode | `gda-tooling-cli` |
| Plugin setup, scenes, nodes, GDScript, resources, TileMap/animation/audio/UI, C# builds | `gda-scene-script` (setup also in `gda-workflow-safety`) |
| Running games, input injection, captures, debugging, tests, RID/physics/navigation | `gda-runtime-debug` |
| Confirmation, error recovery, long-running jobs, safe refactor, skills sync | `gda-workflow-safety` |
| Full end-to-end loop | `gda-e2e-loop` |
| Creating and shipping a game | `gda-game-develop` |

Load only the skill that matches the task; do not pull every reference into context.
