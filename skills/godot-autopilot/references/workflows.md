# Workflows

Long-running work is tracked through jobs. There are no saved workflows; use tool calls and job commands instead.

## 前置检查

```bash
gda job list
```

List active jobs before starting new work. Confirm no duplicate long task is already running.

## 操作：长任务与外壳

```bash
gda test run --detach
echo '{"type":"argv","id":"wf-1","argv":["godot","--version"]}' | gda shell --protocol ndjson --confirm --timeout <sec>
```

Long-running commands return a job id and stream progress to stderr. Shell executes
an argv array (with no shell interpretation) and is high risk. Confirm each high-risk
item individually rather than bulk-confirming.

## 操作：任务管理

```bash
gda job list
gda job status <id>
gda job wait <id> --timeout <sec>
gda job cancel <id> --confirm
gda job logs <id> --cursor <n>
```

List and inspect jobs, wait for one with reconnect, and resume its events from a
cursor. Cancelling is high risk and requires explicit confirmation.

## 观察

```bash
gda job status <id>
```

Read the stage, binding generation and terminal state; a job that reconnects
should preserve its preserved terminal state.

## 验证

Confirm every step reached its expected state and no job is left running before finishing.

## 失败分支

- Job wait timed out: re-attach with the job commands instead of re-launching.
- Result unknown: read state back; do not resend a side-effecting step.
- Cancellation needs confirmation: review the target and re-run with `--confirm`.
