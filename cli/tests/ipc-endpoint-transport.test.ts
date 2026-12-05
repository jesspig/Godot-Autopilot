import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import { afterEach, beforeEach, describe, expect, test } from "bun:test";

import type { GlobalOptions } from "../src/args";
import { run as runCategories } from "../src/commands/categories";
import { run as runDescribe } from "../src/commands/describe";
import { run as runPing } from "../src/commands/ping";
import { run as runSearch } from "../src/commands/search";
import { run as runTools } from "../src/commands/tools";
import { CliError, ExitCode } from "../src/errors";
import { readPluginInstanceIndex } from "../src/instances";
import { gdaRoot } from "../src/platform";
import { parseSocketPathIdentity } from "../src/probe";
import { AmbiguousTargetError, resolveNativeTarget, type TargetContext } from "../src/target";
import type { NativeRequest, NativeSend } from "./support/native-ipc";
import { authOk, authReject, authToken, contentResult, gcpResultResponse, isAuthFrame, rpcError, rpcResult, sendHandshake, startNativeServer } from "./support/native-ipc";

interface RecordingServer {
  port: number;
  requests: NativeRequest[];
  close(): Promise<void>;
}

interface AuthServer extends RecordingServer {
  tokens: unknown[];
}

async function startRecordingServer(business: unknown): Promise<RecordingServer> {
  const server = await startNativeServer((message: NativeRequest, _socket: unknown, send: NativeSend) => {
    if (isAuthFrame(message)) { sendHandshake(message, send); return; }
    send(contentResult(message.id, business));
  });
  return { port: server.port, requests: server.requests, close: server.close };
}

async function startAuthServer(token: string): Promise<AuthServer> {
  const tokens: unknown[] = [];
  const server = await startNativeServer((message: NativeRequest, _socket: unknown, send: NativeSend) => {
    if (isAuthFrame(message)) {
      const presented = authToken(message);
      tokens.push(presented);
      if (presented !== token) {
        authReject(message, send);
        return;
      }
      authOk(message, send);
      return;
    }
    const method = String(message.method ?? "");
    if (method.startsWith("catalog.")) {
      const business = method === "catalog.describe"
        ? { name: "ping", description: "", category: "", schema: {} }
        : [];
      send(gcpResultResponse(message.id, business));
      return;
    }
    if (method === "hello") {
      send(gcpResultResponse(message.id, { instance_id: "gda-t3", capabilities: {} }));
      return;
    }
    send(gcpResultResponse(message.id, { payload: { ok: true } }));
  });
  return { port: server.port, requests: server.requests, tokens, close: server.close };
}

function instanceDir(): string {
  return path.join(gdaRoot(), "projects", "fixture", "instances");
}

function writeIndex(project: string, legacyPort: number, ipc: Record<string, unknown>): void {
  const dir = instanceDir();
  fs.rmSync(dir, { recursive: true, force: true });
  fs.mkdirSync(dir, { recursive: true });
  fs.writeFileSync(path.join(dir, "gda-t3.json"), JSON.stringify({
    instance_id: "gda-t3",
    port: legacyPort,
    pid: process.pid,
    project_path: project,
    endpoints: { ipc },
    started_at: Date.now(),
    version: "0.3.7-dev",
  }), "utf8");
}

function writeRecords(records: Array<Record<string, unknown>>): void {
  const dir = instanceDir();
  fs.rmSync(dir, { recursive: true, force: true });
  fs.mkdirSync(dir, { recursive: true });
  for (const record of records) {
    const id = String(record.instance_id ?? "fixture");
    fs.writeFileSync(path.join(dir, id + ".json"), JSON.stringify(record), "utf8");
  }
}

function captureRun(fn: () => Promise<number>): Promise<{ code: number; stdout: string; stderr: string }> {
  const originalOut = process.stdout.write;
  const originalErr = process.stderr.write;
  let stdout = "";
  let stderr = "";
  process.stdout.write = ((chunk: unknown) => {
    stdout += String(chunk);
    return true;
  }) as typeof process.stdout.write;
  process.stderr.write = ((chunk: unknown) => {
    stderr += String(chunk);
    return true;
  }) as typeof process.stderr.write;
  const restore = (): void => {
    process.stdout.write = originalOut;
    process.stderr.write = originalErr;
  };
  return fn().then(
    (code) => {
      restore();
      return { code, stdout, stderr };
    },
    (error: unknown) => {
      restore();
      throw error;
    },
  );
}

function toolCalls(server: RecordingServer): NativeRequest[] {
  return server.requests.filter((request) => request.method === "call.start");
}

function callParams(request: NativeRequest): Record<string, unknown> {
  const params = request.params;
  if (Array.isArray(params)) {
    const result: Record<string, unknown> = {};
    for (const entry of params as Array<{ key?: unknown; value?: unknown; typed_value?: unknown }>) {
      if (typeof entry.key !== "string") continue;
      result[entry.key] = entry.typed_value !== undefined ? entry.typed_value : entry.value;
    }
    return result;
  }
  return params !== null && typeof params === "object" ? params as Record<string, unknown> : {};
}

let tmp: string;
let prevHome: string | undefined;
let prevCliHome: string | undefined;
let prevPort: string | undefined;

beforeEach(() => {
  tmp = fs.mkdtempSync(path.join(os.tmpdir(), "gda-ipc-endpoint-transport-"));
  prevHome = process.env.GODOT_AUTOPILOT_HOME;
  prevCliHome = process.env.GODOT_AUTOPILOT_CLI_HOME;
  prevPort = process.env.GODOT_AUTOPILOT_PORT;
  process.env.GODOT_AUTOPILOT_HOME = tmp;
  process.env.GODOT_AUTOPILOT_CLI_HOME = tmp;
  delete process.env.GODOT_AUTOPILOT_PORT;
});

afterEach(() => {
  if (prevHome === undefined) delete process.env.GODOT_AUTOPILOT_HOME;
  else process.env.GODOT_AUTOPILOT_HOME = prevHome;
  if (prevCliHome === undefined) delete process.env.GODOT_AUTOPILOT_CLI_HOME;
  else process.env.GODOT_AUTOPILOT_CLI_HOME = prevCliHome;
  if (prevPort === undefined) delete process.env.GODOT_AUTOPILOT_PORT;
  else process.env.GODOT_AUTOPILOT_PORT = prevPort;
  fs.rmSync(tmp, { recursive: true, force: true });
});

describe("顶层命令 IPC 端点透传", () => {
  test("登记端点端口与 legacy 端口不同且带 token 时 ping 连到登记端点并完成鉴权", async () => {
    const legacy = await startRecordingServer({ route: "legacy" });
    const registered = await startAuthServer("registered-token");
    try {
      expect(registered.port).not.toBe(legacy.port);
      const project = path.join(tmp, "proj");
      writeIndex(project, legacy.port, {
        kind: "tcp",
        host: "127.0.0.1",
        port: registered.port,
        token: "registered-token",
      });
      const result = await captureRun(() => runPing([], { project, timeoutText: "5" }));
      expect(result.code).toBe(ExitCode.Success);
      expect(JSON.parse(result.stdout).data).toEqual({ ok: true });
      expect(registered.tokens).toEqual(["registered-token"]);
      expect(toolCalls(registered).map(callParams)).toEqual([
        { tool: "ping" },
      ]);
      expect(legacy.requests).toHaveLength(0);
    } finally {
      await legacy.close();
      await registered.close();
    }
  });

  test("tools list 连到登记端点并按请求形状调用 search_tools", async () => {
    const legacy = await startRecordingServer({ route: "legacy" });
    const registered = await startAuthServer("registered-token");
    try {
      const project = path.join(tmp, "proj");
      writeIndex(project, legacy.port, {
        kind: "tcp",
        host: "127.0.0.1",
        port: registered.port,
        token: "registered-token",
      });
      const result = await captureRun(() => runTools(["list"], { project, timeoutText: "5" }));
      expect(result.code).toBe(ExitCode.Success);
      expect(registered.tokens).toEqual(["registered-token"]);
      expect(toolCalls(registered)).toEqual([]);
      expect(registered.requests.map((request) => request.method)).toContain("catalog.list");
      expect(legacy.requests).toHaveLength(0);
    } finally {
      await legacy.close();
      await registered.close();
    }
  });

  test("旧全局 instances.json 不被读取，ping 只连到每实例登记端点", async () => {
    const stale = await startRecordingServer({ route: "stale" });
    const registered = await startAuthServer("registered-token");
    try {
      const legacyRoot = path.join(gdaRoot(), "instances.json");
      fs.mkdirSync(path.dirname(legacyRoot), { recursive: true });
      fs.writeFileSync(legacyRoot, JSON.stringify([{
        instance_id: "gda-legacy",
        port: stale.port,
        pid: process.pid,
        project_path: path.join(tmp, "proj"),
        endpoints: { ipc: { kind: "tcp", host: "127.0.0.1", port: stale.port, token: "stale" } },
        started_at: Date.now(),
        version: "0.3.5",
      }]), "utf8");
      const project = path.join(tmp, "proj");
      writeIndex(project, stale.port, {
        kind: "tcp",
        host: "127.0.0.1",
        port: registered.port,
        token: "registered-token",
      });
      const result = await captureRun(() => runPing([], { project, timeoutText: "5" }));
      expect(result.code).toBe(ExitCode.Success);
      expect(registered.tokens).toEqual(["registered-token"]);
      expect(stale.requests).toHaveLength(0);
    } finally {
      await stale.close();
      await registered.close();
    }
  });

  const cases: Array<{ name: string; run(opts: GlobalOptions): Promise<number>; method: string; params: Record<string, unknown> }> = [
    { name: "categories", run: (opts) => runCategories([], opts), method: "catalog.list", params: {} },
    { name: "search categories", run: (opts) => runSearch([], opts), method: "catalog.list", params: {} },
    { name: "search tools", run: (opts) => runSearch(["needle"], opts), method: "catalog.search", params: { query: "needle" } },
    { name: "describe", run: (opts) => runDescribe(["ping"], opts), method: "catalog.describe", params: { name: "ping" } },
  ];

  for (const item of cases) {
    test(item.name + " 透传登记端点且不触碰 legacy 端口", async () => {
      const legacy = await startRecordingServer({ route: "legacy" });
      const registered = await startAuthServer("registered-token");
      try {
        const project = path.join(tmp, "proj");
        writeIndex(project, legacy.port, {
          kind: "tcp",
          host: "127.0.0.1",
          port: registered.port,
          token: "registered-token",
        });
        const result = await captureRun(() => item.run({ project, timeoutText: "5" }));
        expect(result.code).toBe(ExitCode.Success);
        expect(registered.tokens).toEqual(["registered-token"]);
        expect(toolCalls(registered)).toEqual([]);
        const matched = registered.requests.filter((request) => request.method === item.method);
        expect(matched).toHaveLength(1);
        const encoded = callParams(matched[0] as NativeRequest);
        for (const [key, value] of Object.entries(item.params)) {
          expect(String(encoded[key])).toBe(String(value));
        }
        expect(legacy.requests).toHaveLength(0);
      } finally {
        await legacy.close();
        await registered.close();
      }
    });
  }

  test("UNIX kind 登记端点把 socket 路径透传到传输层", async () => {
    const legacy = await startRecordingServer({ route: "legacy" });
    try {
      const project = path.join(tmp, "proj");
      const socketPath = path.join(tmp, "gda-t3.sock");
      writeIndex(project, legacy.port, {
        kind: "unix",
        path: socketPath,
        token: "unix-token",
      });
      let caught: unknown;
      try {
        await runPing([], { project, timeoutText: "5" });
      } catch (error) {
        caught = error;
      }
      expect(caught).toBeInstanceOf(CliError);
      expect((caught as CliError).code).toBe(ExitCode.Transport);
      expect((caught as CliError).message).toContain("socket " + socketPath);
      expect(legacy.requests).toHaveLength(0);
    } finally {
      await legacy.close();
    }
  });
});

describe("每实例端点命名与所有权", () => {
  test("登记端点解析新命名与 dev/ino/pid/created_at", () => {
    const project = path.join(tmp, "proj");
    const socketPath = path.join(tmp, "sample_game-ab12cd34-4242-a1b2c3d4.sock");
    writeIndex(project, 9527, {
      kind: "unix",
      path: socketPath,
      token: "registered-token",
      dev: 12,
      ino: 34,
      pid: 4242,
      created_at: 987654,
    });
    const records = readPluginInstanceIndex();
    expect(records).toHaveLength(1);
    expect(records[0].ipcEndpoint?.path).toBe(socketPath);
    expect(records[0].ipcEndpoint?.dev).toBe(12);
    expect(records[0].ipcEndpoint?.ino).toBe(34);
    expect(records[0].ipcEndpoint?.pid).toBe(4242);
    expect(records[0].ipcEndpoint?.createdAt).toBe(987654);
    expect(parseSocketPathIdentity(socketPath)).toEqual({ pid: 4242, suffix: "a1b2c3d4" });
    expect(parseSocketPathIdentity(path.join(tmp, "legacy.sock"))).toBeNull();
  });

  test("同项目两个实例按 id 选择，项目选择仍报歧义", () => {
    const project = path.join(tmp, "proj");
    const firstSocket = path.join(tmp, "sample_game-ab12cd34-" + process.pid + "-a1b2c3d4.sock");
    const secondSocket = path.join(tmp, "sample_game-ab12cd34-" + process.pid + "-b2c3d4e5.sock");
    writeRecords([
      {
        instance_id: "gda-first",
        port: 9527,
        pid: process.pid,
        project_path: project,
        endpoints: { ipc: { kind: "unix", path: firstSocket, token: "first" } },
        started_at: 1000,
        version: "0.3.5",
      },
      {
        instance_id: "gda-second",
        port: 9528,
        pid: process.pid,
        project_path: project,
        endpoints: { ipc: { kind: "unix", path: secondSocket, token: "second" } },
        started_at: 2000,
        version: "0.3.5",
      },
    ]);
    const ctx: TargetContext = {
      findById: () => undefined,
      findLiveByProject: () => undefined,
    };
    const selected = resolveNativeTarget({ id: "gda-second" }, ctx);
    expect(selected.instanceId).toBe("gda-second");
    expect(selected.ipcEndpoint?.path).toBe(secondSocket);
    expect(() => resolveNativeTarget({ project }, ctx)).toThrow(AmbiguousTargetError);
  });
});

