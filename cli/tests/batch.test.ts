import fs from "node:fs";
import net from "node:net";
import os from "node:os";
import path from "node:path";

import { afterEach, beforeEach, describe, expect, test } from "bun:test";

import { parseLoopbackTcpEndpoint, run as batch } from "../src/commands/batch";
import { CliError, ExitCode } from "../src/errors";

function encodeFrame(value: unknown): Buffer {
  const payload = Buffer.from(JSON.stringify(value), "utf8");
  const header = Buffer.alloc(4);
  header.writeUInt32BE(payload.length, 0);
  return Buffer.concat([header, payload]);
}

function frameServer(handler: (message: any, socket: net.Socket) => void): (socket: net.Socket) => void {
  return (socket) => {
    let buffer = Buffer.alloc(0);
    socket.on("data", (chunk: Buffer) => {
      buffer = Buffer.concat([buffer, chunk]);
      while (buffer.length >= 4) {
        const size = buffer.readUInt32BE(0);
        if (buffer.length < 4 + size) return;
        const text = buffer.subarray(4, 4 + size).toString("utf8");
        buffer = buffer.subarray(4 + size);
        try {
          handler(JSON.parse(text), socket);
        } catch {
        }
      }
    });
  };
}

const activeSockets: net.Socket[] = [];
const servers: net.Server[] = [];

function listenLoopback(handler: (socket: net.Socket) => void): Promise<{ server: net.Server; port: number }> {
  return new Promise((resolve, reject) => {
    const server = net.createServer(handler);
    server.on("connection", (socket) => activeSockets.push(socket));
    server.once("error", reject);
    server.listen(0, "127.0.0.1", () => {
      const address = server.address();
      if (address === null || typeof address === "string") {
        reject(new Error("mock IPC server has no TCP port"));
        return;
      }
      resolve({ server, port: address.port });
    });
  });
}

function closeServer(server: net.Server): Promise<void> {
  for (const socket of activeSockets.splice(0)) {
    socket.destroy();
  }
  return new Promise((resolve) => server.close(() => resolve()));
}

function captureOutput(): { stdout(): string; restore(): void } {
  const origOut = process.stdout.write;
  let outBuf = "";
  process.stdout.write = ((chunk: unknown) => {
    outBuf += String(chunk);
    return true;
  }) as typeof process.stdout.write;
  return {
    stdout: () => outBuf,
    restore: () => {
      process.stdout.write = origOut;
    },
  };
}

async function expectSessionClosed(): Promise<void> {
  const socket = activeSockets[0];
  expect(socket).toBeDefined();
  if (socket!.destroyed) return;
  await new Promise<void>((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error("batch IPC session did not close")), 1000);
    socket!.once("close", () => {
      clearTimeout(timer);
      resolve();
    });
  });
  expect(Boolean(socket!.destroyed)).toBe(true);
}

interface ServerState {
  authCount: number;
  calls: string[];
  seenConfirm?: boolean;
}

interface BatchServerOptions {
  failTool?: string | null;
  hangTool?: string | null;
  disconnectTool?: string | null;
  errorTool?: string | null;
}

function gcpParams(params: unknown): Record<string, unknown> {
  const out: Record<string, unknown> = {};
  if (!Array.isArray(params)) return out;
  for (const item of params) {
    if (item === null || typeof item !== "object") continue;
    const record = item as { key?: unknown; value?: unknown; typed_value?: unknown };
    if (typeof record.key !== "string") continue;
    out[record.key] = record.typed_value !== undefined ? record.typed_value : record.value;
  }
  return out;
}

function gcpResponse(
  message: Record<string, unknown>,
  status: string,
  result?: unknown,
  code = 0,
  errorMessage = "",
): Record<string, unknown> {
  return {
    v: 1,
    kind: "response",
    id: "r-" + String(message.id),
    request_id: message.id,
    instance_id: message.instance_id ?? "",
    method: message.method ?? "",
    status,
    error: code,
    error_message: errorMessage,
    params: result === undefined ? [] : [{ key: "result", value: JSON.stringify(result) }],
  };
}

function batchServer(state: ServerState, options: BatchServerOptions = {}): (socket: net.Socket) => void {
  return frameServer((message, socket) => {
    if (message.kind === "auth") {
      state.authCount += 1;
      socket.write(encodeFrame({
        v: 1,
        kind: "auth_response",
        id: message.id,
        status: "ok",
        error: 0,
        error_message: "",
      }));
      return;
    }
    if (message.kind !== "request" || message.method !== "call.start") return;
    const input = gcpParams(message.params);
    const name = typeof input.tool === "string" ? input.tool : "";
    state.calls.push(name);
    if (name === options.disconnectTool) {
      socket.destroy();
      return;
    }
    if (name === options.hangTool) {
      return;
    }
    if (name === options.failTool || name === "fail_tool") {
      state.seenConfirm = input.confirm === true || input.confirm === "true";
      socket.write(encodeFrame(gcpResponse(message, "ok", {
        error: { code: "boom", message: "tool failed" },
      })));
      return;
    }
    if (name === options.errorTool) {
      socket.write(encodeFrame(gcpResponse(message, "error", undefined, 7, "native protocol error")));
      return;
    }
    socket.write(encodeFrame(gcpResponse(message, "ok", {
      payload: { ok: true, tool: name },
      task_id: "",
      request_id: String(message.id),
    })));
  });
}

let dir: string;

beforeEach(() => {
  dir = fs.mkdtempSync(path.join(os.tmpdir(), "gb-"));
});

afterEach(async () => {
  while (servers.length > 0) {
    await closeServer(servers.pop()!);
  }
  fs.rmSync(dir, { recursive: true, force: true });
});

function writeBatchFile(value: unknown, raw?: string): string {
  const file = path.join(dir, "b.json");
  fs.writeFileSync(file, raw ?? JSON.stringify(value));
  return file;
}

describe("gda batch", () => {
  test("两个操作全成功：exit 0、results 两项 ok、只认证一次且均走 call.start", async () => {
    const state: ServerState = { authCount: 0, calls: [] };
    const { server, port } = await listenLoopback(batchServer(state));
    servers.push(server);
    const file = writeBatchFile([{ tool: "alpha", args: { a: 1 } }, { tool: "beta" }]);
    const cap = captureOutput();
    let code: number;
    try {
      code = await batch([], { argsFile: file, socketText: `tcp:127.0.0.1:${port}`, timeoutText: "5" });
    } finally {
      cap.restore();
    }
    expect(code).toBe(ExitCode.Success);
    const output = JSON.parse(cap.stdout()) as { data: { results: unknown[] } };
    expect(output.data.results).toHaveLength(2);
    expect(output.data.results[0]).toMatchObject({ index: 0, tool: "alpha", ok: true });
    expect(output.data.results[1]).toMatchObject({ index: 1, tool: "beta", ok: true });
    expect(state.authCount).toBe(2);
    expect(state.calls).toEqual(["alpha", "beta"]);
  });

  test("一个业务失败：exit 1 且对应项 ok=false，confirm 写入参数", async () => {
    const state: ServerState = { authCount: 0, calls: [] };
    const { server, port } = await listenLoopback(batchServer(state, { failTool: "fail_tool" }));
    servers.push(server);
    const file = writeBatchFile({
      operations: [{ tool: "alpha" }, { tool: "fail_tool", args: {}, confirm: true }],
    });
    const cap = captureOutput();
    let code: number;
    try {
      code = await batch([], { argsFile: file, socketText: `tcp:127.0.0.1:${port}`, timeoutText: "5" });
    } finally {
      cap.restore();
    }
    expect(code).toBe(ExitCode.ToolFailure);
    const output = JSON.parse(cap.stdout()) as { data: { results: { ok: boolean }[] } };
    expect(output.data.results[0].ok).toBe(true);
    expect(output.data.results[1].ok).toBe(false);
    expect(state.seenConfirm).toBe(true);
    expect(state.calls).toEqual(["alpha", "fail_tool"]);
    expect(state.authCount).toBe(2);
  });

  test("stop_on_error=true 在业务失败后停止后续操作，status=partial", async () => {
    const state: ServerState = { authCount: 0, calls: [] };
    const { server, port } = await listenLoopback(batchServer(state, { failTool: "fail_tool" }));
    servers.push(server);
    const file = writeBatchFile({
      operations: [{ tool: "alpha" }, { tool: "fail_tool" }, { tool: "beta" }],
      stop_on_error: true,
      continue_on_error: false,
    });
    const cap = captureOutput();
    let code: number;
    try {
      code = await batch([], { argsFile: file, socketText: `tcp:127.0.0.1:${port}`, timeoutText: "5" });
    } finally {
      cap.restore();
    }
    expect(code).toBe(ExitCode.ToolFailure);
    const output = JSON.parse(cap.stdout()) as {
      data: { status: string; partial: boolean; stopped_by_control: boolean; results: { ok: boolean }[] };
    };
    expect(state.calls).toEqual(["alpha", "fail_tool"]);
    expect(output.data.results).toHaveLength(2);
    expect(output.data.status).toBe("partial");
    expect(output.data.partial).toBe(true);
    expect(output.data.stopped_by_control).toBe(true);
  });

  test("默认 continue_on_error：业务失败后继续执行后续操作", async () => {
    const state: ServerState = { authCount: 0, calls: [] };
    const { server, port } = await listenLoopback(batchServer(state, { failTool: "fail_tool" }));
    servers.push(server);
    const file = writeBatchFile({
      operations: [{ tool: "alpha" }, { tool: "fail_tool" }, { tool: "beta" }],
      continue_on_error: true,
    });
    const cap = captureOutput();
    let code: number;
    try {
      code = await batch([], { argsFile: file, socketText: `tcp:127.0.0.1:${port}`, timeoutText: "5" });
    } finally {
      cap.restore();
    }
    expect(code).toBe(ExitCode.ToolFailure);
    const output = JSON.parse(cap.stdout()) as {
      data: { status: string; partial: boolean; stopped_by_control: boolean; results: { ok: boolean }[] };
    };
    expect(state.calls).toEqual(["alpha", "fail_tool", "beta"]);
    expect(output.data.results).toHaveLength(3);
    expect(output.data.status).toBe("partial");
    expect(output.data.stopped_by_control).toBe(false);
  });

  test("未知顶层控制键报 Usage，且不建立连接", async () => {
    const state: ServerState = { authCount: 0, calls: [] };
    const { server } = await listenLoopback(batchServer(state));
    servers.push(server);
    const file = writeBatchFile({ operations: [{ tool: "alpha" }], stop_on_erorr: true });
    let caught: unknown;
    try {
      await batch([], { argsFile: file, portText: "1" });
    } catch (error) {
      caught = error;
    }
    expect(caught).toBeInstanceOf(CliError);
    expect((caught as CliError).code).toBe(ExitCode.Usage);
    expect((caught as CliError).message).toContain("stop_on_erorr");
    expect(state.authCount).toBe(0);
    expect(state.calls).toEqual([]);
  });

  test("stop_on_error 类型错误报 Usage", async () => {
    const file = writeBatchFile({ operations: [{ tool: "alpha" }], stop_on_error: "yes" });
    let caught: unknown;
    try {
      await batch([], { argsFile: file, portText: "1" });
    } catch (error) {
      caught = error;
    }
    expect(caught).toBeInstanceOf(CliError);
    expect((caught as CliError).code).toBe(ExitCode.Usage);
    expect((caught as CliError).message).toContain("stop_on_error must be a boolean");
  });

  test("IPC 超时立即停止 batch、关闭 session 并返回 Transport", async () => {
    const state: ServerState = { authCount: 0, calls: [] };
    const { server, port } = await listenLoopback(batchServer(state, { hangTool: "alpha" }));
    servers.push(server);
    const file = writeBatchFile([{ tool: "alpha" }, { tool: "beta" }]);
    const cap = captureOutput();
    let code: number;
    try {
      code = await batch([], { argsFile: file, socketText: `tcp:127.0.0.1:${port}`, timeoutText: "0.2" });
    } finally {
      cap.restore();
    }
    expect(code).toBe(ExitCode.Transport);
    const output = JSON.parse(cap.stdout()) as { data: { results: { ok: boolean; error?: string }[] } };
    expect(output.data.results).toHaveLength(1);
    expect(output.data.results[0].ok).toBe(false);
    expect(output.data.results[0].error).toContain("timed out");
    expect(output.data.results[0].error).toContain("not retried");
    expect(state.calls).toEqual(["alpha"]);
    await expectSessionClosed();
  });

  test("IPC 收到工具调用后断开立即停止 batch 并返回 Transport", async () => {
    const state: ServerState = { authCount: 0, calls: [] };
    const { server, port } = await listenLoopback(batchServer(state, { disconnectTool: "alpha" }));
    servers.push(server);
    const file = writeBatchFile([{ tool: "alpha" }, { tool: "beta" }]);
    const cap = captureOutput();
    let code: number;
    try {
      code = await batch([], { argsFile: file, socketText: `tcp:127.0.0.1:${port}`, timeoutText: "2" });
    } finally {
      cap.restore();
    }
    expect(code).toBe(ExitCode.Transport);
    const output = JSON.parse(cap.stdout()) as { data: { results: { ok: boolean; error?: string }[] } };
    expect(output.data.results).toHaveLength(1);
    expect(output.data.results[0].ok).toBe(false);
    expect(output.data.results[0].error).toContain("result is unknown");
    expect(output.data.results[0].error).toContain("not retried");
    expect(state.calls).toEqual(["alpha"]);
  });

  test("GCP 传输级错误立即停止 batch 并保留 Transport 退出码", async () => {
    const state: ServerState = { authCount: 0, calls: [] };
    const { server, port } = await listenLoopback(batchServer(state, { errorTool: "alpha" }));
    servers.push(server);
    const file = writeBatchFile([{ tool: "alpha" }, { tool: "beta" }]);
    const cap = captureOutput();
    let code: number;
    try {
      code = await batch([], { argsFile: file, socketText: `tcp:127.0.0.1:${port}`, timeoutText: "2" });
    } finally {
      cap.restore();
    }
    expect(code).toBe(ExitCode.Transport);
    const output = JSON.parse(cap.stdout()) as { data: { results: Array<{ ok: boolean; error?: string; display?: unknown }> } };
    expect(output.data.results).toHaveLength(1);
    expect(output.data.results[0].ok).toBe(false);
    expect(JSON.stringify(output.data.results[0].display)).toContain("native protocol error");
    expect(state.calls).toEqual(["alpha"]);
    await expectSessionClosed();
  });

  test("非法 batch 文件：exit 3 (Usage)", async () => {
    const file = writeBatchFile(null, '{"operations":');
    let caught: unknown;
    try {
      await batch([], { argsFile: file, portText: "1" });
    } catch (error) {
      caught = error;
    }
    expect(caught).toBeInstanceOf(CliError);
    expect((caught as CliError).code).toBe(ExitCode.Usage);
  });

  test("非环回 tcp endpoint：Usage 错误且不建立连接、不发送令牌", async () => {
    const state: ServerState = { authCount: 0, calls: [] };
    const { server } = await listenLoopback(batchServer(state));
    servers.push(server);
    const file = writeBatchFile([{ tool: "alpha" }]);
    const originalToken = process.env.GODOT_AUTOPILOT_IPC_TOKEN;
    process.env.GODOT_AUTOPILOT_IPC_TOKEN = "secret-token-must-not-leak";
    const cap = captureOutput();
    let caught: unknown;
    try {
      await batch([], { argsFile: file, socketText: "tcp:10.0.0.5:1", timeoutText: "2" });
    } catch (error) {
      caught = error;
    } finally {
      cap.restore();
      if (originalToken === undefined) delete process.env.GODOT_AUTOPILOT_IPC_TOKEN;
      else process.env.GODOT_AUTOPILOT_IPC_TOKEN = originalToken;
    }
    expect(caught).toBeInstanceOf(CliError);
    expect((caught as CliError).code).toBe(ExitCode.Usage);
    expect((caught as CliError).message).toContain("invalid tcp IPC endpoint");
    expect((caught as CliError).suggestion).toContain("loopback-only");
    expect((caught as CliError).suggestion).not.toContain("tcp:<host>:<port>");
    expect(activeSockets).toHaveLength(0);
    expect(state.authCount).toBe(0);
    expect(state.calls).toEqual([]);
    expect(cap.stdout()).toBe("");
  });

  test("环回 tcp endpoint 127.0.0.1 正常解析并携带令牌认证", async () => {
    const state: ServerState = { authCount: 0, calls: [] };
    const seenTokens: unknown[] = [];
    const { server, port } = await listenLoopback(frameServer((message, socket) => {
      if (message.kind === "auth") {
        state.authCount += 1;
        seenTokens.push(message.params?.gda_token);
        socket.write(encodeFrame({
          v: 1,
          kind: "auth_response",
          id: message.id,
          status: "ok",
          error: 0,
          error_message: "",
        }));
        return;
      }
      if (message.kind === "request" && message.method === "call.start") {
        state.calls.push("alpha");
        socket.write(encodeFrame(gcpResponse(message, "ok", {
          payload: { ok: true },
          task_id: "",
          request_id: String(message.id),
        })));
      }
    }));
    servers.push(server);
    const file = writeBatchFile([{ tool: "alpha" }]);
    const originalToken = process.env.GODOT_AUTOPILOT_IPC_TOKEN;
    process.env.GODOT_AUTOPILOT_IPC_TOKEN = "loopback-token";
    const cap = captureOutput();
    let code: number;
    try {
      code = await batch([], { argsFile: file, socketText: `tcp:127.0.0.1:${port}`, timeoutText: "2" });
    } finally {
      cap.restore();
      if (originalToken === undefined) delete process.env.GODOT_AUTOPILOT_IPC_TOKEN;
      else process.env.GODOT_AUTOPILOT_IPC_TOKEN = originalToken;
    }
    expect(code).toBe(ExitCode.Success);
    expect(state.authCount).toBe(1);
    expect(state.calls).toEqual(["alpha"]);
    expect(seenTokens).toEqual(["loopback-token"]);
  });

  test("环回 host 正常解析：127.0.0.1、::1、[::1] 均解析为环回端点", () => {
    for (const [socketText, expectedHost] of [
      ["tcp:127.0.0.1:4242", "127.0.0.1"],
      ["tcp:::1:4242", "::1"],
      ["tcp:[::1]:4242", "::1"],
    ]) {
      expect(parseLoopbackTcpEndpoint(socketText, "token")).toEqual({
        kind: "tcp",
        host: expectedHost,
        port: 4242,
        token: "token",
      });
    }
  });

  test("解析层拒绝非环回 host 且不返回可用于连接的端点", () => {
    for (const socketText of ["tcp:10.0.0.5:1", "tcp:localhost:1", "tcp:0.0.0.0:1", "tcp:127.0.0.1:0"]) {
      let caught: unknown;
      try {
        parseLoopbackTcpEndpoint(socketText, "token");
      } catch (error) {
        caught = error;
      }
      expect(caught).toBeInstanceOf(CliError);
      expect((caught as CliError).code).toBe(ExitCode.Usage);
    }
  });

  test("--port 不再支持：exit 3 (Usage)", async () => {
    const file = writeBatchFile([{ tool: "alpha" }]);
    let caught: unknown;
    try {
      await batch([], { argsFile: file, portText: "1" });
    } catch (error) {
      caught = error;
    }
    expect(caught).toBeInstanceOf(CliError);
    expect((caught as CliError).code).toBe(ExitCode.Usage);
    expect((caught as CliError).message).toContain("--port 不再支持");
  });
});
