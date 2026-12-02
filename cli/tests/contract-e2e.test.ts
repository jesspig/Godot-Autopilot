import { afterAll, beforeAll, describe, expect, test } from "bun:test";
import fs from "node:fs";
import net from "node:net";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

import { fixtureToken, loadAuthFixture, startContractServer, type ContractServer } from "./support/native-ipc";

const ROOT = path.resolve(fileURLToPath(new URL("../..", import.meta.url)));
const CLI_SCRIPT = path.join(ROOT, "cli", "bin", "gda.ts");
const BUN = Bun.which("bun") ?? process.execPath;
const FIXTURE_DIR = path.join(ROOT, "tests", "contract", "fixtures");
const SERVER_WIN = path.join(ROOT, "build", "debug", "tests", "gda_contract_server.exe");
const SERVER_POSIX = path.join(ROOT, "build", "debug", "tests", "gda_contract_server");
const SERVER_PATH = fs.existsSync(SERVER_WIN) ? SERVER_WIN : SERVER_POSIX;
const TMP_ROOT = fs.mkdtempSync(path.join(os.tmpdir(), "gda-contract-e2e-"));
const LOG_PATH = path.join(process.env.GDA_TEST_TMPDIR ?? TMP_ROOT, "contract-e2e.log");
const CALL_TIMEOUT_MS = 30_000;
const TEST_TIMEOUT_MS = 30_000;

function loadFixture(name: string): Record<string, unknown> {
  return JSON.parse(fs.readFileSync(path.join(FIXTURE_DIR, name), "utf8")) as Record<string, unknown>;
}

const CALL_START = loadFixture("call_start.json");
const INSTANCE_ID = String(CALL_START.instance_id);
const RESULT_OK = loadFixture("result_ok.json");
const RESULT_ERROR = loadFixture("result_error.json");
const AUTH_RESPONSE = loadFixture("auth_response.json");

function encodeFrame(value: unknown): Buffer {
  const payload = Buffer.from(JSON.stringify(value), "utf8");
  const header = Buffer.alloc(4);
  header.writeUInt32BE(payload.length, 0);
  return Buffer.concat([header, payload]);
}

function logExchange(label: string, frames: unknown[]): void {
  fs.appendFileSync(LOG_PATH, JSON.stringify({ label, frames }) + "\n", "utf8");
}

function childEnv(): Record<string, string> {
  const env: Record<string, string> = {};
  for (const [key, value] of Object.entries(process.env)) {
    if (value !== undefined) env[key] = value;
  }
  delete env.GODOT_AUTOPILOT_PORT;
  env.GODOT_AUTOPILOT_HOME = TMP_ROOT;
  env.GODOT_AUTOPILOT_USERDATA = TMP_ROOT;
  env.GODOT_AUTOPILOT_CLI_HOME = path.join(TMP_ROOT, "cli");
  env.NO_PROXY = "127.0.0.1,localhost";
  return env;
}

interface RunResult {
  status: number;
  stdout: string;
  stderr: string;
}

async function runCli(args: string[]): Promise<RunResult> {
  const proc = Bun.spawn([BUN, CLI_SCRIPT, "--id", INSTANCE_ID, ...args], {
    cwd: ROOT,
    env: childEnv(),
    stdin: "ignore",
    stdout: "pipe",
    stderr: "pipe",
  });
  const timer = setTimeout(() => proc.kill(), CALL_TIMEOUT_MS);
  const [stdout, stderr, status] = (await Promise.all([
    new Response(proc.stdout).text(),
    new Response(proc.stderr).text(),
    proc.exited,
  ])) as [string, string, number];
  clearTimeout(timer);
  return { status, stdout, stderr };
}

function parseJson(text: string): Record<string, unknown> {
  try {
    return JSON.parse(text) as Record<string, unknown>;
  } catch (error) {
    throw new Error("stdout is not JSON: " + (error as Error).message + " " + text.slice(-400));
  }
}

async function authThen(request: Record<string, unknown>): Promise<unknown[]> {
  return new Promise<unknown[]>((resolve, reject) => {
    const socket = net.createConnection({ host: "127.0.0.1", port: server?.port ?? 0 });
    const frames: unknown[] = [];
    let buffer = Buffer.alloc(0);
    const timer = setTimeout(() => {
      socket.destroy();
      reject(new Error("contract server did not answer in time"));
    }, 10_000);
    socket.on("connect", () => socket.write(encodeFrame(loadAuthFixture("auth_request.json"))));
    socket.on("error", (error) => {
      clearTimeout(timer);
      reject(error);
    });
    socket.on("data", (chunk: Buffer) => {
      buffer = Buffer.concat([buffer, chunk]);
      while (buffer.length >= 4) {
        const size = buffer.readUInt32BE(0);
        if (buffer.length < 4 + size) return;
        const text = buffer.subarray(4, 4 + size).toString("utf8");
        buffer = buffer.subarray(4 + size);
        let frame: unknown;
        try {
          frame = JSON.parse(text);
        } catch {
          clearTimeout(timer);
          socket.destroy();
          reject(new Error("invalid frame from contract server: " + text.slice(0, 200)));
          return;
        }
        frames.push(frame);
        if (frames.length === 1) {
          socket.write(encodeFrame(request));
        } else if (frames.length === 2) {
          clearTimeout(timer);
          logExchange("raw", frames);
          socket.destroy();
          resolve(frames);
          return;
        }
      }
    });
  });
}

let server: ContractServer | undefined;

beforeAll(async () => {
  if (!fs.existsSync(SERVER_PATH)) {
    throw new Error("contract server executable is missing: " + SERVER_PATH);
  }
  process.env.GODOT_AUTOPILOT_HOME = TMP_ROOT;
  process.env.GODOT_AUTOPILOT_CLI_HOME = path.join(TMP_ROOT, "cli");
  server = await startContractServer({
    serverPath: SERVER_PATH,
    fixtureDir: FIXTURE_DIR,
    instanceId: INSTANCE_ID,
    token: fixtureToken(),
  });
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

describe("CLI 对接原生契约服务器", () => {
  test(
    "握手与调用帧使用共享夹具",
    async () => {
      const frames = await authThen(CALL_START);
      const auth = frames[0] as Record<string, unknown>;
      const response = frames[1] as Record<string, unknown>;
      expect(auth.kind).toBe(AUTH_RESPONSE.kind);
      expect(auth.status).toBe(AUTH_RESPONSE.status);
      expect(auth.error).toBe(AUTH_RESPONSE.error);
      expect(String(auth.id)).toBe(String(AUTH_RESPONSE.id));
      expect(auth.request_id).toBe(AUTH_RESPONSE.request_id);
      expect(response.kind).toBe(RESULT_OK.kind);
      expect(response.status).toBe(RESULT_OK.status);
      expect(response.request_id).toBe(RESULT_OK.request_id);
      expect(response.instance_id).toBe(RESULT_OK.instance_id);
      expect(response.method).toBe(RESULT_OK.method);
      expect(response.error).toBe(RESULT_OK.error);
      const expected = (RESULT_OK.params as Array<{ key: string; value: string }>)[0];
      const received = (response.params as Array<{ key: string; value: string }>)[0];
      expect(received.key).toBe(expected.key);
      expect(JSON.parse(received.value)).toEqual(JSON.parse(expected.value));
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "CLI call 链路返回夹具中的业务载荷",
    async () => {
      const result = await runCli(["call", "mock_echo", "--args", '{"k":1}']);
      expect(result.status).toBe(0);
      const body = parseJson(result.stdout);
      expect(body.ok).toBe(true);
      const value = JSON.parse((RESULT_OK.params as Array<{ value: string }>)[0].value) as { payload: unknown };
      expect(body.data).toEqual(value.payload);
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "CLI task 链路完成 call.start 后的 call.get 轮询",
    async () => {
      const result = await runCli(["call", "task_echo", "--args", '{"k":1}']);
      expect(result.status).toBe(0);
      const body = parseJson(result.stdout);
      expect(body.ok).toBe(true);
      expect(JSON.stringify(body.data)).toContain("echo");
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "CLI events 链路订阅并恢复任务事件",
    async () => {
      const call = await runCli(["call", "mock_echo", "--args", '{"k":1}']);
      expect(call.status).toBe(0);
      const result = await runCli(["job", "logs", "--detach", "--limit", "10"]);
      expect(result.status).toBe(0);
      const body = parseJson(result.stdout);
      const data = body.data as { events?: unknown[] };
      expect(body.ok).toBe(true);
      expect(Array.isArray(data.events)).toBe(true);
      expect(data.events?.length ?? 0).toBeGreaterThan(0);
      const first = (data.events ?? [])[0] as { event_type?: unknown };
      expect(first.event_type).toBe("task.updated");
    },
    TEST_TIMEOUT_MS,
  );

  test(
    "错误链路的响应与 CLI 退出码来自共享夹具",
    async () => {
      const denied = { ...CALL_START, id: "gda-denied-1", params: [{ key: "tool", value: "mock_denied" }] };
      const frames = await authThen(denied);
      const response = frames[1] as Record<string, unknown>;
      expect(response.status).toBe(RESULT_ERROR.status);
      expect(response.error).toBe(RESULT_ERROR.error);
      expect(response.error_message).toBe(RESULT_ERROR.error_message);
      expect(response.params).toEqual(RESULT_ERROR.params);
      const cli = await runCli(["call", "mock_denied"]);
      expect(cli.status).toBe(1);
      expect(cli.stderr).toContain(String(RESULT_ERROR.error_message));
    },
    TEST_TIMEOUT_MS,
  );
});
