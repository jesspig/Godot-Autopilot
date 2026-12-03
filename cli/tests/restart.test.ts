import { afterAll, afterEach, beforeAll, beforeEach, describe, expect, test } from "bun:test";
import { spawn } from "node:child_process";
import fs from "node:fs";
import net from "node:net";
import os from "node:os";
import path from "node:path";

import { restartPortNote, run as runRestart } from "../src/commands/restart";
import { ExitCode } from "../src/errors";
import { isAlive, spawnEditor } from "../src/process";
import { loadRegistry, saveRegistry, type InstanceEntry } from "../src/registry";
import { killImage, killPid, removeDirWithRetry, waitDead } from "./support/cleanup";

const RUN_TAG = `gda-restart-${Math.random().toString(36).slice(2, 8)}`;
const TEST_BASE = process.env.GDA_TEST_TMPDIR ?? path.join(process.cwd(), "build", "cli-test-tmp");
const TEST_TIMEOUT_MS = 60_000;

const FAKE_GODOT_SOURCE = `
import fs from "node:fs";
import path from "node:path";
import net from "node:net";
const requested = Number(process.env.GODOT_AUTOPILOT_PORT ?? "0");
let port = requested > 0 ? requested : 9530 + (process.pid % 70);
if (process.argv.includes("--import")) process.exit(0);
if (process.env.GDA_FAKE_GODOT_MODE === "exit") process.exit(3);
const pathIndex = process.argv.indexOf("--path");
const project = pathIndex >= 0 ? process.argv[pathIndex + 1] : "";
const home = process.env.GODOT_AUTOPILOT_HOME ?? "";
let server;
for (let attempt = 0; attempt < 100; attempt += 1) {
  try {
    server = net.createServer((socket) => {
      let buffer = Buffer.alloc(0);
      socket.on("data", (chunk) => {
        buffer = Buffer.concat([buffer, chunk]);
        while (buffer.length >= 4) {
          const size = buffer.readUInt32BE(0);
          if (buffer.length < 4 + size) return;
          const text = buffer.subarray(4, 4 + size).toString("utf8");
          buffer = buffer.subarray(4 + size);
          let body = {};
          try { body = JSON.parse(text); } catch {}
          if (body.method === "notifications/initialized") continue;
          const respond = (envelope) => {
            const payload = Buffer.from(JSON.stringify(envelope), "utf8");
            const header = Buffer.alloc(4);
            header.writeUInt32BE(payload.length, 0);
            socket.write(Buffer.concat([header, payload]));
          };
          if (body.kind === "auth") {
            respond({ v: 1, kind: "auth_response", id: body.id, request_id: body.id, status: "ok", error: 0, error_message: "" });
            continue;
          }
          const result = JSON.stringify({ payload: { ok: true }, task_id: "", request_id: body.id });
          respond({ v: 1, kind: "response", id: body.id, request_id: body.id, instance_id: "", method: body.method, status: "ok", error: 0, error_message: "", params: [{ key: "result", value: result }] });
        }
      });
    });
    await new Promise((resolve, reject) => {
      server.once("error", reject);
      server.listen(port, "127.0.0.1", resolve);
    });
    break;
  } catch (error) {
    if (attempt === 99) throw error;
    await new Promise((resolve) => setTimeout(resolve, 100));
  }
}
if (server === undefined) process.exit(4);
const bound = server.address();
const boundPort = bound !== null && typeof bound === "object" ? bound.port : port;
if (home !== "" && project !== "") {
  const instances = path.join(home, ".godot-autopilot", "projects", "fixture", "instances");
  fs.mkdirSync(instances, { recursive: true });
  fs.writeFileSync(path.join(instances, "fake-" + process.pid + ".json"), JSON.stringify({
    instance_id: "fake-" + process.pid,
    port: boundPort,
    pid: process.pid,
    project_path: project,
    endpoints: {
      ipc: { kind: "tcp", host: "127.0.0.1", port: boundPort, token: "fake-ipc-token", protocol: "gda-ipc-v1", framing: "length-prefixed-json", auth: "token", version: 1 }
    },
    started_at: Date.now(),
    version: "0.3.7-dev"
  }));
}
`;

let tmp: string;
let fakeGodotDir: string;
let fakeGodotExe: string | undefined;
let prevCliHome: string | undefined;
let prevHome: string | undefined;
let prevMulti: string | undefined;
let prevMode: string | undefined;
let editorPids: number[] = [];
let strayPids: number[] = [];

beforeAll(async () => {
  fs.mkdirSync(TEST_BASE, { recursive: true });
  fakeGodotDir = fs.mkdtempSync(path.join(TEST_BASE, `${RUN_TAG}-fake-godot-`));
  const scriptPath = path.join(fakeGodotDir, `${RUN_TAG}.js`);
  fs.writeFileSync(scriptPath, FAKE_GODOT_SOURCE);
  const result = await Bun.build({
    entrypoints: [scriptPath],
    outdir: path.join(fakeGodotDir, "bin"),
    target: "bun",
    compile: true,
  });
  if (!result.success) {
    throw new Error(`fake godot build failed: ${result.logs.join("\n")}`);
  }
  fakeGodotExe = result.outputs[0].path;
  if (process.platform !== "win32") {
    fs.chmodSync(fakeGodotExe, 0o755);
  }
}, TEST_TIMEOUT_MS);

afterAll(async () => {
  if (process.platform === "win32" && fakeGodotExe !== undefined) {
    await killImage(path.basename(fakeGodotExe));
  }
  if (fakeGodotDir !== undefined) {
    await removeDirWithRetry(fakeGodotDir);
  }
}, TEST_TIMEOUT_MS);

beforeEach(() => {
  fs.mkdirSync(TEST_BASE, { recursive: true });
  tmp = fs.mkdtempSync(path.join(TEST_BASE, `${RUN_TAG}-`));
  prevCliHome = process.env.GODOT_AUTOPILOT_CLI_HOME;
  prevHome = process.env.GODOT_AUTOPILOT_HOME;
  prevMulti = process.env.GODOT_AUTOPILOT_ALLOW_MULTI_INSTANCE;
  prevMode = process.env.GDA_FAKE_GODOT_MODE;
  process.env.GODOT_AUTOPILOT_CLI_HOME = tmp;
  process.env.GODOT_AUTOPILOT_HOME = tmp;
  delete process.env.GODOT_AUTOPILOT_ALLOW_MULTI_INSTANCE;
  delete process.env.GODOT_AUTOPILOT_PORT;
  delete process.env.GDA_FAKE_GODOT_MODE;
  editorPids = [];
  strayPids = [];
});

afterEach(async () => {
  try {
    for (const entry of registeredInstances()) {
      await killPid(entry.pid);
    }
    for (const pid of [...editorPids, ...strayPids]) {
      await killPid(pid);
    }
  } catch (error) {
    process.stderr.write(`[cleanup] restart cleanup failed: ${String(error)}\n`);
  } finally {
    restoreEnv("GODOT_AUTOPILOT_CLI_HOME", prevCliHome);
    restoreEnv("GODOT_AUTOPILOT_HOME", prevHome);
    restoreEnv("GODOT_AUTOPILOT_ALLOW_MULTI_INSTANCE", prevMulti);
    restoreEnv("GDA_FAKE_GODOT_MODE", prevMode);
    await removeDirWithRetry(tmp);
  }
}, TEST_TIMEOUT_MS);

function restoreEnv(name: string, value: string | undefined): void {
  if (value === undefined) delete process.env[name];
  else process.env[name] = value;
}

function registeredInstances(): InstanceEntry[] {
  try {
    return loadRegistry().instances;
  } catch {
    return [];
  }
}

function makeProjectDir(): string {
  const dir = path.join(tmp, "proj");
  fs.mkdirSync(dir, { recursive: true });
  return dir;
}

function findFreePort(): Promise<number> {
  return new Promise((resolve, reject) => {
    let attempt = 0;
    const tryListen = (): void => {
      const candidate = 20000 + Math.floor(Math.random() * 10000);
      const server = net.createServer();
      server.once("error", () => {
        attempt += 1;
        if (attempt >= 100) {
          reject(new Error("no free port in 20000-29999"));
          return;
        }
        tryListen();
      });
      server.listen(candidate, "127.0.0.1", () => {
        server.close(() => resolve(candidate));
      });
    };
    tryListen();
  });
}

function makeEntry(params: { project: string; port: number; pid: number; godot?: string; headless?: boolean }): InstanceEntry {
  return {
    id: `p${params.pid}`,
    project: params.project,
    port: params.port,
    pid: params.pid,
    startedAt: new Date().toISOString(),
    headless: params.headless ?? true,
    godot: params.godot ?? fakeGodotExe!,
    log: path.join(tmp, `editor-${params.pid}.log`),
  };
}

function writeEntry(entry: InstanceEntry): void {
  saveRegistry({ version: 1, instances: [entry] });
}

async function startEditor(projectDir: string, port: number): Promise<number> {
  process.env.GODOT_AUTOPILOT_PORT = String(port);
  const result = await spawnEditor({
    projectDir,
    headless: true,
    godot: fakeGodotExe!,
    logPath: path.join(tmp, `old-${Date.now()}.log`),
  });
  editorPids.push(result.pid);
  return result.pid;
}

async function captureStdout(fn: () => Promise<number>): Promise<{ code: number; stdout: string; stderr: string }> {
  const outChunks: string[] = [];
  const errChunks: string[] = [];
  const origOut = process.stdout.write;
  const origErr = process.stderr.write;
  process.stdout.write = ((chunk: unknown) => {
    outChunks.push(String(chunk));
    return true;
  }) as typeof process.stdout.write;
  process.stderr.write = ((chunk: unknown) => {
    errChunks.push(String(chunk));
    return true;
  }) as typeof process.stderr.write;
  try {
    const code = await fn();
    return { code, stdout: outChunks.join(""), stderr: errChunks.join("") };
  } finally {
    process.stdout.write = origOut;
    process.stderr.write = origErr;
  }
}

async function stubbornProcess(): Promise<number> {
  const child = spawn(
    process.execPath,
    ["-e", "process.on('SIGTERM',()=>{});console.log('ready');setTimeout(()=>{},30000)"],
    { stdio: ["ignore", "pipe", "ignore"] },
  );
  const pid = child.pid;
  if (pid === undefined) throw new Error("failed to spawn the stubborn helper");
  await new Promise<void>((resolve, reject) => {
    if (child.stdout === null) {
      reject(new Error("stubborn helper stdout is unavailable"));
      return;
    }
    child.stdout.once("data", () => resolve());
    child.once("error", (error) => reject(error));
    child.once("exit", (code) => reject(new Error(`stubborn helper exited early: ${code}`)));
  });
  strayPids.push(pid);
  return pid;
}

describe("restart", () => {
  test("重启成功：停止旧实例并按原端口、原 headless、原 godot 重新启动", async () => {
    const projectDir = makeProjectDir();
    const port = await findFreePort();
    const oldPid = await startEditor(projectDir, port);
    writeEntry(makeEntry({ project: projectDir, port, pid: oldPid }));

    const { code, stdout, stderr } = await captureStdout(() =>
      runRestart([`p${oldPid}`], {
        noImport: true,
        waitText: "10",
      }),
    );

    if (code !== ExitCode.Success) console.error("RESTART_STDERR", stderr);
    expect(code).toBe(ExitCode.Success);
    const body = JSON.parse(stdout) as { ok: boolean; data: Record<string, unknown> };
    const result = body.data as { restarted: boolean; previous: unknown; port: number; project: string; headless: boolean; id: string; pid: number; live: boolean };
    expect(body.ok).toBe(true);
    expect(result.restarted).toBe(true);
    expect(result.previous).toEqual({ id: `p${oldPid}`, pid: oldPid, port });
    expect(result.port).toBe(port);
    expect(result.project).toBe(path.resolve(projectDir));
    expect(result.headless).toBe(true);
    expect(result.id).toBe(`p${result.pid}`);
    expect(result.id).not.toBe(`p${oldPid}`);
    expect(result.live).toBe(true);
    editorPids.push(result.pid);

    expect(isAlive(oldPid)).toBe(false);
    const instances = loadRegistry().instances;
    expect(instances).toHaveLength(1);
    expect(instances[0].id).toBe(result.id);
    expect(instances[0].port).toBe(port);
    expect(instances[0].headless).toBe(true);
    expect(instances[0].godot).toBe(fakeGodotExe!);
  }, TEST_TIMEOUT_MS);

  test("停止超时：--wait 的秒数同时约束停止阶段，超时后不启动新实例并保留旧登记", async () => {
    const projectDir = makeProjectDir();
    const port = await findFreePort();
    const pid = await stubbornProcess();
    writeEntry(makeEntry({ project: projectDir, port, pid, headless: false }));

    const { code, stdout, stderr } = await captureStdout(() =>
      runRestart([`p${pid}`], { noImport: true, waitText: "1" }),
    );

    expect(code).toBe(ExitCode.Transport);
    expect(stdout.trim()).toBe("");
    expect(stderr).toContain(`instance p${pid} (pid ${pid}) is still running after 1s`);
    expect(stderr).toContain("refusing to start a replacement");
    expect(isAlive(pid)).toBe(true);
    expect(loadRegistry().instances).toHaveLength(1);
  }, 30_000);

  test("启动失败：回滚新进程并提示原实例已停止", async () => {
    const projectDir = makeProjectDir();
    const port = await findFreePort();
    const oldPid = await startEditor(projectDir, port);
    writeEntry(makeEntry({ project: projectDir, port, pid: oldPid }));
    process.env.GDA_FAKE_GODOT_MODE = "exit";

    const { code, stdout, stderr } = await captureStdout(() =>
      runRestart([`p${oldPid}`], { force: true, noImport: true, waitText: "3" }),
    );

    expect(code).toBe(ExitCode.Transport);
    expect(stdout.trim()).toBe("");
    expect(stderr).toMatch(/did not register an instance within|exited before the plugin registered an instance/);
    expect(stderr).toContain(`the original instance p${oldPid} (pid ${oldPid}) was already stopped`);
    expect(isAlive(oldPid)).toBe(false);
    expect(loadRegistry().instances).toHaveLength(0);
  }, TEST_TIMEOUT_MS);

  test("--force 强杀忽略优雅信号的旧实例后重启", async () => {
    const projectDir = makeProjectDir();
    const port = await findFreePort();
    const pid = await stubbornProcess();
    writeEntry(makeEntry({ project: projectDir, port, pid }));

    const { code, stdout } = await captureStdout(() =>
      runRestart([`p${pid}`], { force: true, noImport: true, waitText: "10" }),
    );

    expect(code).toBe(ExitCode.Success);
    const result = JSON.parse(stdout).data as { previous: { pid: number; port: number }; pid: number; port: number };
    expect(result.previous.pid).toBe(pid);
    expect(result.previous.port).toBe(port);
    expect(result.pid).not.toBe(pid);
    expect(result.port).toBeGreaterThan(0);
    editorPids.push(result.pid);
    expect(isAlive(pid)).toBe(false);
    expect(loadRegistry().instances).toHaveLength(1);
  }, TEST_TIMEOUT_MS);
});


describe("restart 覆盖恢复（注入式零等待）", () => {
  test("未命中实例时返回传输错误且不写登记", async () => {
    const { code, stdout, stderr } = await captureStdout(() => runRestart(["p99999999"], { noImport: true }));
    expect(code).toBe(ExitCode.Transport);
    expect(stdout.trim()).toBe("");
    expect(stderr).not.toContain('"restarted":true');
    expect(registeredInstances()).toHaveLength(0);
  });

  test("位置 id 与 --id 互斥时报用法错误", async () => {
    const { code, stderr } = await captureStdout(() => runRestart(["p1"], { id: "p1", noImport: true }));
    expect(code).toBe(ExitCode.Usage);
    expect(stderr).toContain("use only one of");
  });

  test("端口说明函数保持同端口不提示、变端口提示插件决定", async () => {
    expect(restartPortNote(9530, 9530)).toBeNull();
    const note = restartPortNote(9530, 9531);
    expect(note).toContain("9531");
    expect(note).toContain("plugin");
  });
});
