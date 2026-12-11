---
name: gda-workflow-safety
description: "GDA workflow and safety: high-risk confirmation gates, error recovery, jobs and shell long tasks, plugin/skill installation, offline setup, safe rename, and skills sync. Use when handling gda confirmation or redaction, failure recovery, long-running jobs, installation and updates, safe refactors, or bundled skill sync; not for scene/script authoring, runtime debugging itself, or the end-to-end loop."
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
