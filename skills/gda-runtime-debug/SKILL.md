---
name: gda-runtime-debug
description: "GDA runtime, debugging, and testing: start/stop games, inject input, capture screenshots, read debugger streams and error watermarks, run suites and jobs, and call RID/physics/navigation/rendering servers. Use when running a Godot game, injecting input, capturing evidence, locating errors, running tests, or making low-level server calls; not for scene/script authoring, the end-to-end loop, or toolchain source changes."
---

# GDA Runtime, Debugging, and Testing

This skill owns in-editor verification and diagnosis. Starting, stopping, input injection, eval, scenario, and repro are high-risk runtime changes: confirm them, read state back when the result is unknown, and never resend blindly.

## Core loop

1. Observe: `gda game status`, `gda debug status`, `gda test list` to avoid duplicate starts and suites you have not enumerated.
2. Drive: `gda game play/input/capture`, align input to rendered frames, and collect the scene with `gda debug output/stack/inspect/trace` and `gda debug repro`.
3. Read back: check the game log and debugger errors; success means the error watermark returned to zero and no new errors appeared.
4. Long jobs: detached calls return a job id; track it with `gda job list/status/wait/logs/cancel` instead of relaunching the work.

## References

| Task | File |
| --- | --- |
| Game start/stop, input, capture, eval, scenario | `references/runtime.md` |
| Debug stream, stack, object inspection, trace, repro, report | `references/debugging.md` |
| Test suites, inline/scenario tests, watch, JUnit | `references/testing.md` |
| RID, physics, navigation, rendering server tools | `references/servers.md` |
| Playtest + capture + debug report workflow | `references/recipes/playtest-debug.md` |
| Non-destructive recovery after a failure | `references/recipes/error-recovery.md` |

Invalid RIDs and wrong thread context are common silent failures; verify both before a server call. Confirmation and exit-code rules belong to `gda-workflow-safety`.
