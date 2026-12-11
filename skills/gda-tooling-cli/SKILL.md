---
name: gda-tooling-cli
description: "GDA CLI and tool discovery: command manifest, JSON envelope, exit codes, args-file, jobs, offline catalogs, tool search/describe/aliases. Use when working with gda command syntax, envelope checks, argument files, long jobs, discovering tool names or aliases, or offline/air-gapped use; not for scene/script authoring, runtime debugging, or the end-to-end loop."
---

# GDA Tooling and CLI

This skill owns the command surface and tool surface. It never hard-codes names, flags, arguments, or counts: they change with the CLI and must come from the runtime manifest.

## Discover and call

1. Run `gda commands --json` for the authoritative command/flag list and `gda status --format json` for the connection record.
2. Use `gda tool list`, `gda tool search <query>`, and `gda tool describe <tool>`: search by object first, then read the schema, required `action`/`mode`, and side-effect annotations before the first call.
3. Short arguments go in `--args`; long JSON goes in `--args-file`; a single `-` reads from stdin. The two flags are mutually exclusive.

## Verdicts

Check the JSON envelope fields `ok`, `command`, `data`, `error`, `meta`, and `warnings`, then classify the outcome by exit code: success, tool/business failure, transport/environment failure, usage error, confirmation required (nothing sent), user declined, or interrupted. The last two are not tool failures. `request_sent=false` means nothing reached the editor; when the result is unknown, read state back instead of resending a side-effecting call.

## References

| Topic | File |
| --- | --- |
| Command manifest, envelope, exit codes, args-file, shell, jobs | `references/cli.md` |
| Tool catalog, search/describe, aliases, generic calls | `references/tools.md` |
| Offline doctor, offline catalog, docs cache, skills and update checks | `references/offline.md` |

High-risk confirmation and recovery rules belong to `gda-workflow-safety`; this skill only defines tool syntax and verdicts.
