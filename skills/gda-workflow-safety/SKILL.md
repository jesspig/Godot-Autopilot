---
name: gda-workflow-safety
description: "GDA safety, installation and recovery: confirmation gates, failure handling, long tasks, plugin/skill install, offline setup and safe refactors. Use when a gda call needs confirmation, fails, runs long, installs components, or changes installed skills; not for concrete scene edits or runtime debugging."
---

# GDA Workflow and Safety

The high-risk classes `destructive`, `process`, `code_execute`, and `game_runtime` are stop-and-review signals. A `confirmation_required` envelope has `request_sent=false`: nothing was sent. Review the tool, target, risk, and arguments, then re-run the same command with `--confirm`. Never bypass the gate with an alias or another tool; a non-interactive session without `--confirm` stops. Confirm high-risk items one by one in a batch instead of bulk approving.

## Operating rules

- Read the target back after every write; when the result is unknown, inspect state before resending any side-effecting call.
- Overwrites, renames/moves, deletes, stopping the game, and cancelling jobs require explicit confirmation.
- Classify failures first: business error, environment error, usage error, or confirmation gate. Do not retry a non-retryable error blindly.
- Track long tasks to a terminal state via job id; read back the actual cancellation stage.

## References

| Task | File |
| --- | --- |
| Confirmation gate, high-risk actions, read-back, failure branches | `references/safety.md` |
| Jobs, NDJSON shell, long-task progress and cancellation | `references/workflows.md` |
| Plugin install, editor start, skill install, doctor | `references/setup.md` |
| Long-task workflow | `references/recipes/long-task.md` |
| Safe rename/move/replace workflow | `references/recipes/safe-refactor.md` |
| Skill book and documentation sync | `references/recipes/skills-sync.md` |

CLI syntax and exit codes belong to `gda-tooling-cli`; game runtime and debugging belong to `gda-runtime-debug`.
