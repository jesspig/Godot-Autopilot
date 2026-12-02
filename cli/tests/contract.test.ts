import { afterAll, beforeAll, beforeEach, describe, expect, test } from "bun:test";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";
import net from "node:net";
import { sendHandshake, startNativeServer, type NativeServer } from "./support/native-ipc";
import { nativeOutcomeForPayload } from "../src/discovery";
import { ExitCode, GCP_EXIT_CODES } from "../src/errors";
import { extractPayload, nativeExitCode, toolOutcomeEnvelope, toolOutcomeExitCode } from "../src/payload";

const ROOT = path.resolve(fileURLToPath(new URL("../..", import.meta.url)));
const CLI_SCRIPT = path.join(ROOT, "cli", "bin", "gda.ts");
const BUN = Bun.which("bun") ?? process.execPath;
const CALL_TIMEOUT_MS = 30_000;
const TEST_TIMEOUT_MS = 30_000;
const TMP_ROOT = fs.mkdtempSync(path.join(os.tmpdir(), "gda-contract-"));
const PNG_B64 =
  "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQG" +
  "AhKmMIQAAAABJRU5ErkJggg==";
const SEARCH_RESULTS = [{ name: "mock_tool", score: 0.99 }];
const FIXTURE_DIR = path.join(ROOT, "tests", "contract", "fixtures");
function loadFixture(name: string): Record<string, unknown> {
  return JSON.parse(fs.readFileSync(path.join(FIXTURE_DIR, name), "utf8")) as Record<string, unknown>;
}
const CATALOG_ENTRY = loadFixture("catalog_entry.json");
const RESULT_OK_FIXTURE = loadFixture("result_ok.json");

function gcpParams(params: unknown): Record<string, unknown> {
  const out: Record<string, unknown> = {};
  if (!Array.isArray(params)) return out;
  for (const item of params) {
    if (item === null || typeof item !== "object") continue;
    const record = item as { key?: unknown; value?: unknown; typed_value?: unknown };
    if (typeof record.key !== "string") continue;
    let value: unknown = record.value;
    if (record.typed_value !== undefined) {
      value = record.typed_value;
    } else if (typeof value === "string" && /^-?\d+(\.\d+)?$/.test(value)) {
      value = Number(value);
    }
    out[record.key] = value;
  }
  return out;
}

function gcpResponse(
  message: Record<string, unknown>,
  status: string,
  business?: unknown,
  errorCode = 0,
  errorMessage = "",
): Record<string, unknown> {
  const response: Record<string, unknown> = { ...RESULT_OK_FIXTURE };
  response.id = "r-" + String(message.id);
  response.request_id = message.id;
  response.instance_id = message.instance_id ?? "";
  response.method = message.method ?? "";
  response.status = status;
  response.error = errorCode;
  response.error_message = errorMessage;
  response.params = business === undefined ? [] : [{ key: "result", value: JSON.stringify(business) }];
  return response;
}

function routeGcp(message: Record<string, unknown>): Record<string, unknown> {
  const method = typeof message.method === "string" ? message.method : "";
  state.methods.push(method);
  const args = gcpParams(message.params);
  if (method === "call.start") {
    const tool = String(args.tool ?? "");
    const callArgs: Record<string, unknown> = {};
    for (const [key, value] of Object.entries(args)) {
      if (key !== "tool") callArgs[key] = value;
    }
    state.lastDirectName = tool;
    state.lastWrappedParams = {
      name: "call_tool",
      arguments: { name: tool, arguments: callArgs },
    };
    const ok = (payload: unknown) => gcpResponse(message, "ok", {
      payload,
      task_id: "",
      request_id: String(message.id),
    });
    if (tool === "ping") return ok({ pong: true });
    if (tool === "system_status") return ok({ ok: true, engine: "mock", status: "ready" });
    if (tool === "mock_echo") return ok({ echo: callArgs });
    if (tool === "mock_image") {
      return gcpResponse(message, "ok", {
        content: [{ type: "image", data: PNG_B64, mimeType: "image/png" }],
      });
    }
    if (tool === "mock_rpc_error") {
      return gcpResponse(message, "error", undefined, -32000, "mock top-level JSON-RPC error");
    }
    if (tool === "mock_503") return gcpResponse(message, "error", undefined, -32003, "editor busy");
    return ok({ error: { code: -32602, message: "unknown tool: " + tool } });
  }
  if (method === "catalog.list") {
    state.lastDirectName = "list_categories";
    return gcpResponse(message, "ok", [CATALOG_ENTRY]);
  }
  if (method === "catalog.search") {
    state.lastDirectName = "search_tools";
    state.lastSearchArgs = {
      query: args.query,
      category: args.category,
      tags: typeof args.tags === "string" ? args.tags.split(",") : undefined,
    };
    return gcpResponse(message, "ok", [{ ...CATALOG_ENTRY, score: 0.99 }]);
  }
  if (method === "catalog.describe") {
    state.lastDirectName = "get_tool_detail";
    return gcpResponse(message, "ok", {
      name: args.name,
      description: "mock tool",
      inputSchema: { type: "object", properties: {} },
    });
  }
  return gcpResponse(message, "error", undefined, -32601, "unknown method: " + method);
}

interface MockState {
  initialized: boolean;
  methods: string[];
  lastSearchArgs: unknown;
  lastDirectName: unknown;
  lastWrappedParams: unknown;
}

const state: MockState = {
  initialized: false,
  methods: [],
  lastSearchArgs: undefined,
  lastDirectName: undefined,
  lastWrappedParams: undefined,
};

function errorEnvelope(_status: number, body: unknown): Record<string, unknown> {
  return body as Record<string, unknown>;
}

function frameEnvelope(envelope: Record<string, unknown>, _multiline = false): Record<string, unknown> {
  return envelope;
}

function okResponse(reqId: unknown, business: unknown): Record<string, unknown> {
  return frameEnvelope({
    jsonrpc: "2.0",
    id: reqId,
    result: { content: [{ type: "text", text: JSON.stringify(business) }] },
  });
}

function rpcErrorResponse(reqId: unknown, message: string): Record<string, unknown> {
  return frameEnvelope({
    jsonrpc: "2.0",
    id: reqId,
    error: { code: -32602, message },
  });
}

function routeDirect(reqId: unknown, name: unknown, args: Record<string, unknown>): Record<string, unknown> {
  if (name === "ping") {
    state.lastWrappedParams = { name: "call_tool", arguments: { name: "ping", arguments: args } };
    return routeWrapped(reqId, "ping", args);
  }
  if (name === "list_categories") return okResponse(reqId, { categories: ["mock-cat"] });
  if (name === "search_tools") {
    state.lastSearchArgs = args;
    return frameEnvelope(
      {
        jsonrpc: "2.0",
        id: reqId,
        result: {
          content: [
            { type: "text", text: JSON.stringify({ results: SEARCH_RESULTS }) },
          ],
        },
      },
      true,
    );
  }
  if (name === "get_tool_detail") {
    const tool = typeof args.name === "string" ? args.name : "mock_tool";
    return okResponse(reqId, {
      name: tool,
      description: "mock tool",
      inputSchema: { type: "object", properties: {} },
    });
  }
  if (name === "mock_503") {
    return errorEnvelope(503, { error: { code: -32603, message: "editor busy" } });
  }
  if (name === "mock_rpc_error") return rpcErrorResponse(reqId, "mock top-level JSON-RPC error");
  return okResponse(reqId, { error: { code: -32602, message: `unknown tool: ${String(name)}` } });
}

function routeWrapped(reqId: unknown, inner: unknown, innerArgs: unknown): Record<string, unknown> {
  if (inner === "ping") return okResponse(reqId, { pong: true });
  if (inner === "system_status") {
    return okResponse(reqId, { ok: true, engine: "mock", status: "ready" });
  }
  if (inner === "mock_echo") return okResponse(reqId, { echo: innerArgs });
  if (inner === "mock_image") {
    return frameEnvelope({
      jsonrpc: "2.0",
      id: reqId,
      result: { content: [{ type: "image", data: PNG_B64, mimeType: "image/png" }] },
    });
  }
  if (inner === "mock_503") {
    return errorEnvelope(503, { error: { code: -32603, message: "editor busy" } });
  }
  if (inner === "mock_rpc_error") return rpcErrorResponse(reqId, "mock top-level JSON-RPC error");
  return okResponse(reqId, { error: { code: -32602, message: `unknown tool: ${String(inner)}` } });
}

async function handle(message: Record<string, unknown>): Promise<Record<string, unknown> | null> {
  const body: unknown = message;
  if (body === null || typeof body !== "object" || Array.isArray(body)) {
    return errorEnvelope(400, { error: { code: -32600, message: "invalid request" } });
  }
  const record = body as Record<string, unknown>;
  if (record.kind === "auth") return loadFixture("auth_response.json");
  if (record.kind === "request") return routeGcp(record);
  const method = record.method;
  state.methods.push(typeof method === "string" ? method : String(method));
  const reqId = record.id;
  if (method === "initialize") {
    state.initialized = true;
    return frameEnvelope({
      jsonrpc: "2.0",
      id: reqId,
      result: {
        capabilities: { tools: {} },
        protocolVersion: "1",
        serverInfo: { name: "mock-gda", version: "0.3.7" },
      },
    });
  }
  if (method === "notifications/initialized") return null;
  if (method !== "tools/call") {
    return errorEnvelope(400, {
      jsonrpc: "2.0",
      id: reqId,
      error: { code: -32600, message: "bad method" },
    });
  }
  if (!state.initialized) {
    return errorEnvelope(400, {
      jsonrpc: "2.0",
      id: reqId,
      error: { code: -32600, message: "invalid request: tools/call" },
    });
  }
  const paramsRaw = record.params;
  const params: Record<string, unknown> =
    paramsRaw !== null && typeof paramsRaw === "object" && !Array.isArray(paramsRaw)
      ? (paramsRaw as Record<string, unknown>)
      : {};
  const argsRaw = params.arguments;
  const args: Record<string, unknown> =
    argsRaw !== null && typeof argsRaw === "object" && !Array.isArray(argsRaw)
      ? (argsRaw as Record<string, unknown>)
      : {};
  const name = params.name;
  if (name === "call_tool") {
    state.lastWrappedParams = Object.fromEntries(
      Object.entries(params).filter(([key]) => key !== "_meta"),
    );
    const innerName = args.name;
    const innerArgs = Object.prototype.hasOwnProperty.call(args, "arguments")
      ? args.arguments
      : {};
    return routeWrapped(reqId, innerName, innerArgs);
  }
  state.lastDirectName = name;
  return routeDirect(reqId, name, args);
}

let server: NativeServer | undefined;
let port = 0;

beforeAll(async () => {
  process.env.GODOT_AUTOPILOT_HOME = TMP_ROOT;
  process.env.GODOT_AUTOPILOT_CLI_HOME = path.join(TMP_ROOT, "cli");
  server = await startNativeServer(async (message, _socket, send) => {
    const response = await handle(message as Record<string, unknown>);
    if (response !== null) send({ ...response, id: message.id });
  });
  port = server.port;
});

afterAll(async () => {
  await server?.close();
  delete process.env.GODOT_AUTOPILOT_HOME;
  delete process.env.GODOT_AUTOPILOT_CLI_HOME;
  try {
    fs.rmSync(TMP_ROOT, { recursive: true, force: true });
  } catch {
    return;
  }
});

beforeEach(() => {
  state.lastSearchArgs = undefined;
  state.lastDirectName = undefined;
  state.lastWrappedParams = undefined;
});

interface RunOptions {
  envPort?: number;
  timeoutMs?: number;
}

interface RunResult {
  status: number;
  stdout: string;
  stderr: string;
}

function childEnv(options: RunOptions): Record<string, string> {
  const env: Record<string, string> = {};
  for (const [key, value] of Object.entries(process.env)) {
    if (value !== undefined) env[key] = value;
  }
  delete env.GODOT_AUTOPILOT_PORT;
  if (options.envPort !== undefined) env.GODOT_AUTOPILOT_PORT = String(options.envPort);
  env.GODOT_AUTOPILOT_HOME = TMP_ROOT;
  env.GODOT_AUTOPILOT_USERDATA = TMP_ROOT;
  env.GODOT_AUTOPILOT_CLI_HOME = path.join(TMP_ROOT, "cli");
  for (const key of [
    "HTTP_PROXY",
    "HTTPS_PROXY",
    "ALL_PROXY",
    "http_proxy",
    "https_proxy",
    "all_proxy",
  ]) {
    delete env[key];
  }
  env.NO_PROXY = "127.0.0.1,localhost";
  return env;
}

async function runCli(args: string[], options: RunOptions = {}): Promise<RunResult> {
  const timeoutMs = options.timeoutMs ?? CALL_TIMEOUT_MS;
  const proc = Bun.spawn([BUN, CLI_SCRIPT, ...args], {
    cwd: ROOT,
    env: childEnv(options),
    stdin: "ignore",
    stdout: "pipe",
    stderr: "pipe",
  });
  let timedOut = false;
  const timer = setTimeout(() => {
    timedOut = true;
    try {
      proc.kill();
    } catch {
      return;
    }
  }, timeoutMs);
  const [stdout, stderr, status] = (await Promise.all([
    new Response(proc.stdout).text(),
    new Response(proc.stderr).text(),
    proc.exited,
  ])) as [string, string, number];
  clearTimeout(timer);
  if (timedOut) throw new Error(`CLI call timed out after ${timeoutMs} ms: ${args.join(" ")}`);
  return { status, stdout, stderr };
}

async function cliRun(args: string[], options: RunOptions = {}): Promise<RunResult> {
  return runCli(["--id", "gda-test-native-" + String(port), ...args], options);
}

async function freePort(): Promise<number> {
  const probe = net.createServer();
  await new Promise<void>((resolve) => probe.listen(0, "127.0.0.1", resolve));
  const found = (probe.address() as net.AddressInfo).port;
  await new Promise<void>((resolve) => probe.close(() => resolve()));
  return found;
}

function parseJson(text: string): unknown {
  try {
    return JSON.parse(text);
  } catch (error) {
    throw new Error(`stdout is not JSON (${(error as Error).message}): ${text.slice(-500)}`);
  }
}

function checkStatus(result: RunResult, status: number): void {
  if (result.status !== status) {
    throw new Error(
      `expected exit ${status}, got ${result.status}; stdout=${result.stdout.slice(-300)} stderr=${result.stderr.slice(-500)}`,
    );
  }
}

describe("CLI native IPC contract", () => {
  test(
    "ping: direct tools/call name=ping, compact stdout",
    async () => {
      state.initialized = false;
      state.methods = [];
      const result = await cliRun(["ping"]);
      checkStatus(result, 0);
      expect((parseJson(result.stdout) as { data: unknown }).data).toEqual({ pong: true });
      expect(result.stdout.trim()).not.toContain("\n");
      expect(state.lastDirectName).toBe("ping");
      expect(state.lastWrappedParams).toEqual({
        name: "call_tool",
        arguments: { name: "ping", arguments: {} },
      });
      expect(state.methods).toEqual(["call.start"]);
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "status: rich status body wraps system_status",
    async () => {
      const result = await cliRun(["status"]);
      checkStatus(result, 0);
      const body = parseJson(result.stdout) as {
        ok: boolean;
        command: string;
        data: { server: Record<string, unknown> };
      };
      expect(body.ok).toBe(true);
      expect(body.command).toBe("editor.status");
      expect(body.data.server).toEqual({ ok: true, engine: "mock", status: "ready" });
      expect(state.lastWrappedParams).toEqual({
        name: "call_tool",
        arguments: { name: "system_status", arguments: {} },
      });
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "categories: direct meta tool",
    async () => {
      const result = await cliRun(["categories"]);
      checkStatus(result, 0);
      expect((parseJson(result.stdout) as { data: unknown }).data).toEqual({ categories: ["mock-cat"] });
      expect(state.lastDirectName).toBe("list_categories");
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "search: projection of tools/call payload",
    async () => {
      const result = await cliRun(["search", "q"]);
      checkStatus(result, 0);
      expect((parseJson(result.stdout) as { data: unknown }).data).toEqual({ results: SEARCH_RESULTS });
      expect(state.lastDirectName).toBe("search_tools");
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "search filters: category and tags forwarded",
    async () => {
      const result = await cliRun(["search", "mock", "--category", "mock-cat", "--tags", "a,b"]);
      checkStatus(result, 0);
      expect((parseJson(result.stdout) as { data: unknown }).data).toEqual({ results: SEARCH_RESULTS });
      const seen = state.lastSearchArgs as Record<string, unknown> | undefined;
      expect(seen?.category).toBe("mock-cat");
      expect(seen?.tags).toEqual(["a", "b"]);
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "describe: direct get_tool_detail",
    async () => {
      const result = await cliRun(["describe", "mock_tool"]);
      checkStatus(result, 0);
      const body = parseJson(result.stdout) as { data: Record<string, unknown> };
      expect(body.data.name).toBe("mock_tool");
      expect("inputSchema" in body.data).toBe(true);
      expect(state.lastDirectName).toBe("get_tool_detail");
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "call: wraps call_tool and ignores traceparent _meta",
    async () => {
      const result = await cliRun(["call", "mock_echo", "--args", '{"k":1}']);
      checkStatus(result, 0);
      expect((parseJson(result.stdout) as { data: unknown }).data).toEqual({ echo: { k: 1 } });
      expect(state.lastWrappedParams).toEqual({
        name: "call_tool",
        arguments: { name: "mock_echo", arguments: { k: 1 } },
      });
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "call: --args and --args-file are equivalent",
    async () => {
      const payload = { x: 1, s: "hi" };
      const argsFile = path.join(TMP_ROOT, "args.json");
      fs.writeFileSync(argsFile, JSON.stringify(payload));
      const first = await cliRun(["call", "mock_echo", "--args", JSON.stringify(payload)]);
      const second = await cliRun(["call", "mock_echo", "--args-file", argsFile]);
      checkStatus(first, 0);
      checkStatus(second, 0);
      expect((parseJson(first.stdout) as { data: unknown }).data).toEqual({ echo: payload });
      expect((parseJson(second.stdout) as { data: unknown }).data).toEqual({ echo: payload });
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "call: meta tool goes direct",
    async () => {
      const result = await cliRun(["call", "ping"]);
      checkStatus(result, 0);
      expect((parseJson(result.stdout) as { data: unknown }).data).toEqual({ pong: true });
      expect(state.lastDirectName).toBe("ping");
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "tool-level failure exits 1",
    async () => {
      const result = await cliRun(["call", "no_such_tool_xyz"]);
      checkStatus(result, 1);
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "top-level JSON-RPC error exits 1 and surfaces the message",
    async () => {
      const result = await cliRun(["call", "mock_rpc_error"]);
      checkStatus(result, 1);
      expect(result.stderr).toContain("mock top-level JSON-RPC error");
      const body = parseJson(result.stdout) as {
        ok: boolean;
        data: unknown;
        error: { code: string };
      };
      expect(body.ok).toBe(false);
      expect(body.data).toBeNull();
      expect(body.error.code).toBe("TOOL_FAILURE");
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "native IPC disconnect exits 2",
    async () => {
      const local = await startNativeServer((message, socket) => {
        if (message.kind === "auth") {
          sendHandshake(message, () => {});
          socket.destroy();
        }
      });
      try {
        const result = await runCli(["--id", "gda-test-native-" + String(local.port), "ping"]);
        checkStatus(result, 2);
        expect(result.stderr).toContain("IPC");
      } finally {
        await local.close();
      }
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "connection refused exits 2",
    async () => {
      const closed = await freePort();
      const result = await runCli(["--id", "gda-test-native-" + String(closed), "ping"]);
      checkStatus(result, 2);
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "usage errors exit 3",
    async () => {
      for (const args of [["describe"], ["call"], ["boguscmd"]]) {
        const result = await runCli(args);
        checkStatus(result, 3);
      }
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "image payload is saved without leaking base64",
    async () => {
      const imageDir = fs.mkdtempSync(path.join(TMP_ROOT, "images-"));
      const result = await cliRun(["call", "mock_image", "--save-images", imageDir]);
      checkStatus(result, 0);
      expect(result.stdout).not.toContain(PNG_B64.slice(0, 40));
      const body = parseJson(result.stdout) as {
        data: { images?: Array<{ saved?: boolean }> };
      };
      expect(Array.isArray(body.data.images)).toBe(true);
      expect(body.data.images?.[0]?.saved).toBe(true);
      const pngs = fs.readdirSync(imageDir).filter((name) => name.endsWith(".png"));
      expect(pngs).toHaveLength(1);
      const magic = fs.readFileSync(path.join(imageDir, pngs[0])).subarray(0, 8);
      const expected = Buffer.from(PNG_B64, "base64").subarray(0, 8);
      expect(magic.equals(expected)).toBe(true);
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "--port 不再支持并给出明确错误",
    async () => {
      const result = await runCli(["--port", String(port), "ping"]);
      checkStatus(result, 3);
      expect(result.stderr).toContain("--port 不再支持");
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "GODOT_AUTOPILOT_PORT 不再支持",
    async () => {
      const result = await runCli(["ping"], { envPort: port });
      checkStatus(result, 3);
      expect(result.stderr).toContain("GODOT_AUTOPILOT_PORT");
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "pretty output indents but keeps the same payload",
    async () => {
      const result = await cliRun(["ping", "--pretty"]);
      checkStatus(result, 0);
      expect(result.stdout.trim().split(/\r?\n/).length).toBeGreaterThan(1);
      expect(result.stdout).toContain('  "pong": true');
      expect((parseJson(result.stdout) as { data: unknown }).data).toEqual({ pong: true });
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "invalid JSON frame exits 2",
    async () => {
      const local = await startNativeServer((message, socket, send) => {
        if (message.kind === "auth") {
          sendHandshake(message, send);
          return;
        }
        const payload = Buffer.from("{not-json}", "utf8");
        const header = Buffer.alloc(4);
        header.writeUInt32BE(payload.length, 0);
        socket.write(Buffer.concat([header, payload]));
      });
      try {
        const result = await runCli(["--id", "gda-test-native-" + String(local.port), "ping"]);
        checkStatus(result, 2);
        expect(result.stderr).toContain("not valid JSON");
      } finally {
        await local.close();
      }
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "client timeout exits 2",
    async () => {
      const local = await startNativeServer(async (message, _socket, send) => {
        if (message.kind === "auth") {
          sendHandshake(message, send);
          return;
        }
        await Bun.sleep(300);
        send({ jsonrpc: "2.0", id: message.id, result: { content: [] } });
      });
      try {
        const result = await runCli(["--id", "gda-test-native-" + String(local.port), "ping", "--timeout", "0.05"]);
        checkStatus(result, 2);
        expect(result.stderr).toContain("timed out");
      } finally {
        await local.close();
      }
    },
    TEST_TIMEOUT_MS,
  );
});

describe("CLI golden output contract", () => {
  test(
    "MCP content and GCP payload produce the same stdout shape and exit codes",
    () => {
      const callStart = loadFixture("call_start.json");
      const resultOk = loadFixture("result_ok.json");
      const resultError = loadFixture("result_error.json");
      const encoded = gcpParams(callStart.params);
      expect(encoded.nested).toEqual({ a: [1, 2] });
      expect(CATALOG_ENTRY.name).toBe("mock_tool");

      const resultParams = resultOk.params as Array<{ key: string; value: string }>;
      const resultRecord = JSON.parse(resultParams[0].value) as { payload: unknown };
      const legacyOk = {
        id: 1,
        result: { content: [{ type: "text", text: JSON.stringify(resultRecord.payload) }] },
      };
      const nativeOk = nativeOutcomeForPayload(resultRecord.payload);
      const before = extractPayload(legacyOk, {});
      const after = extractPayload(nativeOk, {});
      expect(after.display).toEqual(before.display);
      expect(after.toolFailed).toBe(before.toolFailed);
      expect(nativeOk.ok).toBe(true);

      const legacyError = {
        id: 1,
        error: { code: -32000, message: resultError.error_message },
      };
      const nativeError = nativeOutcomeForPayload(
        null,
        Number(resultError.error),
        String(resultError.error_message),
      );
      const beforeError = extractPayload(legacyError, {});
      const afterError = extractPayload(nativeError, {});
      expect(Object.keys(afterError.display as object).sort()).toEqual(
        Object.keys(beforeError.display as object).sort(),
      );
      expect((afterError.display as { error: { message: string } }).error.message).toBe(
        (beforeError.display as { error: { message: string } }).error.message,
      );
      expect(afterError.toolFailed).toBe(beforeError.toolFailed);
      expect(nativeExitCode(nativeError)).toBe(ExitCode.ConfirmationRequired);
    },
    TEST_TIMEOUT_MS,
  );
});
describe("ToolOutcome boundary mapping", () => {
  test("CLI exit table matches the shared error-code fixture", () => {
    const fixture = loadFixture("error_codes.json") as Record<string, number>;
    for (const [code, exitCode] of Object.entries(fixture)) {
      expect(GCP_EXIT_CODES[Number(code)]).toBe(exitCode);
    }
  });

  test("ToolOutcome error envelope preserves display and exit mapping", () => {
    const failed = {
      ok: false,
      code: Number(loadFixture("result_error.json").error),
      message: String(loadFixture("result_error.json").error_message),
      retryable: false,
      payload: null,
    };
    expect(toolOutcomeExitCode(failed)).toBe(ExitCode.ConfirmationRequired);
    const extracted = extractPayload(toolOutcomeEnvelope(failed), {});
    expect(extracted.toolFailed).toBe(true);
    expect((extracted.display as { error: { code: number; message: string } }).error.code).toBe(failed.code);
    expect((extracted.display as { error: { code: number; message: string } }).error.message).toBe(failed.message);
    const ok = { ok: true, code: 0, message: "", retryable: false, payload: { pong: true } };
    expect(toolOutcomeExitCode(ok)).toBe(ExitCode.Success);
    expect(extractPayload(toolOutcomeEnvelope(ok), {}).display).toEqual({ pong: true });
  });
});
