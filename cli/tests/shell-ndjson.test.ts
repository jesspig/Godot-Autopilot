import { describe, expect, test } from "bun:test";

import type { GlobalOptions } from "../src/args";
import { createShellSession, run as runShell, type ShellFrame } from "../src/commands/shell";
import { CliError, ConfirmationRequiredError, ExitCode } from "../src/errors";

function collect(): { frames: ShellFrame[]; emit(frame: ShellFrame): void } {
  const frames: ShellFrame[] = [];
  return { frames, emit: (frame) => frames.push(frame) };
}

function waitFor(frames: ShellFrame[], type: string, timeoutMs = 5_000): Promise<ShellFrame> {
  const existing = frames.find((frame) => frame.type === type);
  if (existing !== undefined) return Promise.resolve(existing);
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error(`missing frame type ${type}`)), timeoutMs);
    const poller = setInterval(() => {
      const frame = frames.find((entry) => entry.type === type);
      if (frame !== undefined) {
        clearInterval(poller);
        clearTimeout(timer);
        resolve(frame);
      }
    }, 10);
  });
}

describe("gda shell --protocol ndjson", () => {
  test("argv 请求经 argv 路径回显 id 与 argv，子进程退出码如实回传", async () => {
    const sink = collect();
    const session = createShellSession(sink.emit, { confirm: true });
    await session.handle(JSON.stringify({
      type: "argv",
      id: "run-1",
      argv: [process.execPath, "-e", "process.stdout.write('{\"ok\":true}\\n'); process.exit(7)"],
    }));
    const argvFrame = await waitFor(sink.frames, "argv");
    expect(argvFrame.id).toBe("run-1");
    expect(argvFrame.argv).toEqual([process.execPath, "-e", expect.any(String)]);
    const envelope = await waitFor(sink.frames, "envelope");
    expect(envelope.id).toBe("run-1");
    expect((envelope.envelope as { ok?: boolean }).ok).toBe(true);
    const exit = await waitFor(sink.frames, "exitCode");
    expect(exit.id).toBe("run-1");
    expect(exit.exitCode).toBe(7);
    await session.shutdown();
  }, 10_000);

  test("独立 shell 操作符 argv 元素与空 argv 被拒绝", async () => {
    const sink = collect();
    const session = createShellSession(sink.emit, { confirm: true });
    for (const item of [";", "|", "&", "`", "$("]) {
      let caught: unknown;
      try {
        await session.handle(JSON.stringify({ type: "run", id: "bad-meta", argv: [item] }));
      } catch (error) {
        caught = error;
      }
      expect(caught).toBeInstanceOf(CliError);
      expect((caught as CliError).message).toContain("shell operator argv elements");
    }
    await expect(session.handle(JSON.stringify({ type: "run", id: "bad-empty", argv: [] }))).rejects.toThrow("non-empty executable");
    expect(sink.frames.filter((frame) => frame.type === "argv")).toEqual([]);
  });

  test("缺 --confirm 抛确认错误且不启动子进程", async () => {
    const sink = collect();
    const session = createShellSession(sink.emit);
    let caught: unknown;
    try {
      await session.handle(JSON.stringify({ type: "run", id: "denied", argv: [process.execPath, "-e", ""] }));
    } catch (error) {
      caught = error;
    }
    expect(caught).toBeInstanceOf(ConfirmationRequiredError);
    expect((caught as CliError).code).toBe(ExitCode.ConfirmationRequired);
    expect((caught as Error).message).toContain("--confirm");
    expect(sink.frames).toEqual([]);
    await session.shutdown();
  });

  test("超时 kill 子进程并产生结构化 timeout error", async () => {
    const sink = collect();
    const session = createShellSession(sink.emit, { confirm: true, timeoutMs: 50 });
    await session.handle(JSON.stringify({ type: "argv", id: "slow", argv: [process.execPath, "-e", "setTimeout(()=>{},30000)"] }));
    const error = await waitFor(sink.frames, "error");
    expect(error.id).toBe("slow");
    expect(error.error).toContain("timed out");
    expect(error.timeout).toBe(true);
    expect(sink.frames.some((frame) => frame.type === "exitCode" && frame.id === "slow")).toBe(false);
    await session.shutdown();
  });

  test("超长 argv 被 usage 错误拒绝", async () => {
    const sink = collect();
    const session = createShellSession(sink.emit, { confirm: true });
    const big = "x".repeat(64 * 1024 + 1);
    await expect(session.handle(JSON.stringify({ type: "argv", id: "huge", argv: [process.execPath, big] }))).rejects.toThrow("exceeds");
    expect(sink.frames).toEqual([]);
    await session.shutdown();
  });

  test("envelope 请求按 id 转发", async () => {
    const sink = collect();
    const session = createShellSession(sink.emit);
    await session.handle(JSON.stringify({ type: "envelope", id: "env-1", envelope: { schema_version: 1, ok: true } }));
    expect(sink.frames).toEqual([{ type: "envelope", id: "env-1", envelope: { schema_version: 1, ok: true } }]);
  });

  test("shutdown 请求终止子进程并确认 id", async () => {
    const sink = collect();
    const session = createShellSession(sink.emit, { confirm: true });
    await session.handle(JSON.stringify({ type: "argv", id: "long-1", argv: [process.execPath, "-e", "setTimeout(()=>{},30000)"] }));
    const done = await session.handle(JSON.stringify({ type: "shutdown", id: "shutdown-1" }));
    expect(done).toBe(true);
    const shutdown = sink.frames.find((frame) => frame.type === "shutdown");
    expect(shutdown?.id).toBe("shutdown-1");
    expect(shutdown?.ok).toBe(true);
    await session.shutdown();
  }, 10_000);

  test("未知请求类型产生 error frame", async () => {
    const sink = collect();
    const session = createShellSession(sink.emit);
    await session.handle(JSON.stringify({ type: "unknown", id: "bad-1" }));
    expect(sink.frames[0]).toEqual({ type: "error", id: "bad-1", error: "unknown shell request type: unknown" });
  });

  test("非 ndjson protocol 报用法错误", async () => {
    let caught: unknown;
    try {
      await runShell([], {} as GlobalOptions);
    } catch (error) {
      caught = error;
    }
    expect(caught).toBeInstanceOf(CliError);
    expect((caught as CliError).message).toContain("--protocol ndjson");
  });

  test("非法 --timeout 报用法错误", async () => {
    let caught: unknown;
    try {
      await runShell([], { "--protocol": "ndjson", timeoutText: "abc" } as GlobalOptions);
    } catch (error) {
      caught = error;
    }
    expect(caught).toBeInstanceOf(CliError);
    expect((caught as CliError).message).toContain("--timeout");
  });
});
