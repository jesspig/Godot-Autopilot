import { spawn, type ChildProcess } from "node:child_process";

import type { GlobalOptions } from "../args";
import { ConfirmationRequiredError, CliError, ExitCode } from "../errors";

export type ShellFrame = Record<string, unknown>;

export interface ShellSession {
  handle(line: string): Promise<boolean>;
  shutdown(): Promise<void>;
}

const SHELL_ARGV_MAX_BYTES = 64 * 1024;
const SHELL_REQUEST_MAX_BYTES = 4 * 1024 * 1024;
const SHELL_CARRY_MAX_BYTES = 4 * 1024 * 1024;
const SHELL_DEFAULT_TIMEOUT_MS = 30_000;
const SHELL_TIMEOUT_MAX_MS = 3_600_000;

function parseRequest(line: string): Record<string, unknown> {
  if (Buffer.byteLength(line, "utf8") > SHELL_REQUEST_MAX_BYTES) {
    throw new CliError(ExitCode.Usage, `shell ndjson request exceeds ${SHELL_REQUEST_MAX_BYTES} bytes.`);
  }
  let parsed: unknown;
  try {
    parsed = JSON.parse(line);
  } catch {
    throw new CliError(ExitCode.Usage, "shell ndjson line is not valid JSON.");
  }
  if (parsed === null || typeof parsed !== "object" || Array.isArray(parsed)) {
    throw new CliError(ExitCode.Usage, "shell ndjson request must be a JSON object.");
  }
  return parsed as Record<string, unknown>;
}

function requestId(request: Record<string, unknown>): string {
  const id = request.id;
  if (typeof id !== "string" || id === "") {
    throw new CliError(ExitCode.Usage, "shell ndjson request requires a string id.");
  }
  return id;
}

function validateArgv(argv: string[]): string[] {
  if (argv.length === 0 || argv[0] === "") {
    throw new CliError(ExitCode.Usage, "shell ndjson run requires a non-empty executable in argv.");
  }
  let bytes = 0;
  for (const item of argv) {
    if ([";", "|", "&", "`", "$(", "${"].includes(item)) {
      throw new CliError(ExitCode.Usage, "shell ndjson run rejects shell operator argv elements.");
    }
    bytes += Buffer.byteLength(item, "utf8");
  }
  if (bytes > SHELL_ARGV_MAX_BYTES) {
    throw new CliError(ExitCode.Usage, `shell ndjson run argv exceeds ${SHELL_ARGV_MAX_BYTES} bytes.`);
  }
  return argv;
}

function argvFor(request: Record<string, unknown>): string[] {
  const argv = request.argv;
  if (!Array.isArray(argv) || argv.some((item) => typeof item !== "string")) {
    throw new CliError(ExitCode.Usage, "shell ndjson run requires argv: string[].");
  }
  return validateArgv(argv as string[]);
}

function timeoutMsFor(request: Record<string, unknown>): number {
  const value = request.timeout;
  if (value === undefined) return SHELL_DEFAULT_TIMEOUT_MS;
  if (typeof value !== "number" || !Number.isFinite(value) || value <= 0) {
    throw new CliError(ExitCode.Usage, "shell ndjson run requires timeout to be a positive number of seconds.");
  }
  const ms = Math.round(value * 1000);
  if (ms > SHELL_TIMEOUT_MAX_MS) {
    throw new CliError(ExitCode.Usage, `shell ndjson run timeout exceeds ${SHELL_TIMEOUT_MAX_MS / 1000} seconds.`);
  }
  return ms;
}

interface SessionOptions {
  confirm?: boolean;
  timeoutMs?: number;
}

export function createShellSession(emit: (frame: ShellFrame) => void, options: SessionOptions = {}): ShellSession {
  const children = new Map<string, ChildProcess>();
  const timers = new Map<string, ReturnType<typeof setTimeout>>();

  function clearTimer(id: string): void {
    const timer = timers.get(id);
    if (timer !== undefined) {
      clearTimeout(timer);
      timers.delete(id);
    }
  }

  function appendCarry(current: string, chunk: Buffer, id: string, onLine: (line: string) => void): string {
    const next = current + chunk.toString("utf8");
    if (Buffer.byteLength(next, "utf8") > SHELL_CARRY_MAX_BYTES) {
      clearTimer(id);
      emit({ type: "error", id, error: `shell output carry exceeds ${SHELL_CARRY_MAX_BYTES} bytes.` });
      return "";
    }
    const lines = next.split(/\r?\n/);
    const carry = lines.pop() ?? "";
    for (const line of lines) onLine(line);
    return carry;
  }

  function track(id: string, child: ChildProcess, timeoutMs: number): void {
    children.set(id, child);
    let carry = "";
    let timedOut = false;
    const timer = setTimeout(() => {
      timedOut = true;
      child.kill("SIGKILL");
      emit({ type: "error", id, error: `shell command timed out after ${timeoutMs} ms.`, timeout: true });
    }, timeoutMs);
    timer.unref?.();
    timers.set(id, timer);
    child.stdout?.on("data", (chunk: Buffer) => {
      carry = appendCarry(carry, chunk, id, (line) => {
        if (line.trim() === "") return;
        let envelope: unknown;
        try {
          envelope = JSON.parse(line);
        } catch {
          envelope = { text: line };
        }
        emit({ type: "envelope", id, envelope });
      });
    });
    child.stderr?.on("data", (chunk: Buffer) => {
      carry = appendCarry(carry, chunk, id, (line) => {
        emit({ type: "envelope", id, envelope: { stderr: line } });
      });
    });
    child.once("error", (error) => {
      clearTimer(id);
      children.delete(id);
      emit({ type: "envelope", id, envelope: { error: error.message } });
      emit({ type: "exitCode", id, exitCode: 1 });
    });
    child.once("close", (code) => {
      clearTimer(id);
      children.delete(id);
      if (timedOut) return;
      emit({ type: "exitCode", id, exitCode: code ?? 1 });
    });
  }

  return {
    async handle(line: string): Promise<boolean> {
      if (line.trim() === "") return false;
      const request = parseRequest(line);
      const id = requestId(request);
      const type = request.type;
      if (type === "shutdown") {
        for (const timer of timers.values()) clearTimeout(timer);
        timers.clear();
        for (const child of children.values()) child.kill();
        children.clear();
        emit({ type: "shutdown", id, ok: true });
        return true;
      }
      if (type === "envelope") {
        emit({ type: "envelope", id, envelope: request.envelope ?? null });
        return false;
      }
      if (type === "run" || type === "argv" || type === "command") {
        if (options.confirm !== true) {
          throw new ConfirmationRequiredError(
            "gda shell run requires --confirm; no process was started.",
            { command: "shell.run", tool: "shell_run", target: id, risk: "high", args: { type } },
            "review the argv and re-run with --confirm.",
          );
        }
        const argv = argvFor(request);
        emit({ type: "argv", id, argv });
        const timeoutMs = options.timeoutMs ?? timeoutMsFor(request);
        const child = spawn(argv[0], argv.slice(1));
        track(id, child, timeoutMs);
        return false;
      }
      emit({ type: "error", id, error: `unknown shell request type: ${String(type)}` });
      return false;
    },
    async shutdown(): Promise<void> {
      for (const timer of timers.values()) clearTimeout(timer);
      timers.clear();
      for (const child of children.values()) child.kill();
      children.clear();
    },
  };
}

function shellTimeoutMs(text: string | undefined): number {
  if (text === undefined) return SHELL_DEFAULT_TIMEOUT_MS;
  if (!/^\d+(?:\.\d+)?$/.test(text)) {
    throw new CliError(ExitCode.Usage, `--timeout must be a positive number of seconds, got: ${text}`);
  }
  const seconds = Number(text);
  const ms = Math.round(seconds * 1000);
  if (ms <= 0 || ms > SHELL_TIMEOUT_MAX_MS) {
    throw new CliError(ExitCode.Usage, `--timeout must be between 0 and ${SHELL_TIMEOUT_MAX_MS / 1000} seconds, got: ${text}`);
  }
  return ms;
}

export async function run(_positional: string[], opts: GlobalOptions): Promise<number> {
  const protocol = ((opts as unknown as Record<string, unknown>)["--protocol"] ?? "text");
  if (protocol !== "ndjson") {
    throw new CliError(ExitCode.Usage, "gda shell only supports --protocol ndjson in this stage.");
  }
  const timeoutMs = shellTimeoutMs(opts.timeoutText);
  const session = createShellSession((frame) => {
    process.stdout.write(`${JSON.stringify(frame)}\n`);
  }, { confirm: opts.confirm === true, timeoutMs });
  let carry = "";
  for await (const chunk of process.stdin) {
    carry = appendRunCarry(carry, chunk, (line) => {
      void session.handle(line).catch((error: unknown) => {
        const message = error instanceof Error ? error.message : String(error);
        process.stdout.write(`${JSON.stringify({ type: "error", id: "usage", error: message })}\n`);
      });
    });
  }
  if (carry.trim() !== "" && await session.handle(carry)) {
    await session.shutdown();
    return ExitCode.Success;
  }
  await session.shutdown();
  process.stdout.write(`${JSON.stringify({ type: "shutdown", id: "eof", ok: true })}\n`);
  return ExitCode.Success;
}

function appendRunCarry(current: string, chunk: Buffer, onLine: (line: string) => void): string {
  const next = current + chunk.toString("utf8");
  if (Buffer.byteLength(next, "utf8") > SHELL_CARRY_MAX_BYTES) {
    throw new CliError(ExitCode.Usage, `shell stdin carry exceeds ${SHELL_CARRY_MAX_BYTES} bytes.`);
  }
  const lines = next.split(/\r?\n/);
  const carry = lines.pop() ?? "";
  for (const line of lines) onLine(line);
  return carry;
}
