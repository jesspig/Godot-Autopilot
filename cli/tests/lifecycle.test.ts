import { writePluginInstances } from "./support/plugin-instances";
import { afterEach, afterAll, beforeAll, beforeEach, describe, expect, test } from "bun:test";
import { spawn, spawnSync } from "node:child_process";
import fs from "node:fs";
import net from "node:net";
import os from "node:os";
import path from "node:path";

import { run as runList } from "../src/commands/list";
import { run as runLogs } from "../src/commands/logs";
import { run as runStart } from "../src/commands/start";
import { run as runStop } from "../src/commands/stop";
import { ExitCode } from "../src/errors";
import { MULTI_INSTANCE_ENV } from "../src/preflight";
import { isAlive, processStartTime, stopForce } from "../src/process";
import { findById, findLiveByProject, loadRegistry, stateDir, type InstanceEntry } from "../src/registry";
import { resolveTarget } from "../src/target";
import { killImage, killPid, removeDirWithRetry, waitDead, waitFor } from "./support/cleanup";

// ping 探测与编译产物冷启动引入固定延迟，2s 阈值在系统负载高时不足
// 首次执行的编译产物冷启动实测 3.5-3.8s（缓存命中后 ~1s），3s 就绪预算必然偶发超时
const START_READY_MAX_MS = 10_000;
const START_WAIT_TEXT = "10";
const TEST_TIMEOUT_MS = 60_000;
const HOOK_TIMEOUT_MS = 60_000;

const RUN_TAG = `gda-lifecycle-${Math.random().toString(36).slice(2, 8)}`;
const TEST_TMPDIR_ENV = "GDA_TEST_TMPDIR";

let testTmpRoot: string | undefined;

function childWriteProbe(dir: string): string | null {
  const probePath = path.join(dir, `${RUN_TAG}-child-write-probe.txt`);
  const probe = spawnSync(
    process.execPath,
    ["-e", `require("node:fs").writeFileSync(${JSON.stringify(probePath)}, "ok")`],
    { encoding: "utf8", timeout: 15_000 },
  );
  const output = `${probe.stdout ?? ""}${probe.stderr ?? ""}`.trim();
  if (probe.error !== undefined) return `spawn failed: ${probe.error.message}`;
  if (probe.status !== 0) {
    return `child exited with ${probe.status ?? "unknown"}${output === "" ? "" : `: ${output}`}`;
  }
  let content: string;
  try {
    content = fs.readFileSync(probePath, "utf8");
  } catch (error) {
    return `probe file missing: ${String(error)}`;
  } finally {
    fs.rmSync(probePath, { force: true });
  }
  return content === "ok" ? null : `probe file has unexpected content: ${JSON.stringify(content)}`;
}

function writableTmpRoot(): string {
  if (testTmpRoot !== undefined) return testTmpRoot;
  const candidates = [
    process.env[TEST_TMPDIR_ENV],
    path.resolve(import.meta.dir, "..", "..", "build", "cli-test-tmp"),
    os.tmpdir(),
  ].filter((value): value is string => typeof value === "string" && value.length > 0);
  const rejected: string[] = [];
  for (const base of candidates) {
    try {
      fs.mkdirSync(base, { recursive: true });
      const probeDir = fs.mkdtempSync(path.join(base, `${RUN_TAG}-tmp-probe-`));
      const failure = childWriteProbe(probeDir);
      fs.rmSync(probeDir, { recursive: true, force: true });
      if (failure === null) {
        testTmpRoot = base;
        if (rejected.length > 0) {
          process.stderr.write(`[temp] using ${base}; rejected: ${rejected.join("; ")}\n`);
        }
        return base;
      }
      rejected.push(`${base}: ${failure}`);
    } catch (error) {
      rejected.push(`${base}: ${String(error)}`);
    }
  }
  throw new Error(
    `no writable temp root for the CLI lifecycle tests (set ${TEST_TMPDIR_ENV}); tried: ${rejected.join("; ")}`,
  );
}

function makeTempDir(prefix: string): string {
  return fs.mkdtempSync(path.join(writableTmpRoot(), prefix));
}

async function sigtermIgnoringPid(): Promise<number> {
  const child = spawn(
    process.execPath,
    ["-e", "process.on('SIGTERM',()=>{});console.log('ready');setTimeout(()=>{},20000)"],
    { stdio: ["ignore", "pipe", "ignore"] },
  );
  const pid = child.pid;
  if (pid === undefined) throw new Error("failed to spawn the stop helper");
  await new Promise<void>((resolve, reject) => {
    if (child.stdout === null) {
      reject(new Error("stop helper stdout is unavailable"));
      return;
    }
    child.stdout.once("data", () => resolve());
    child.once("error", (error) => reject(error));
    child.once("exit", (code) => reject(new Error(`stop helper exited early: ${code}`)));
  });
  return pid;
}

async function deadPid(): Promise<number> {
  const child = spawn(process.execPath, ["-e", "process.exit(0)"], { stdio: "ignore" });
  const pid = child.pid;
  if (pid === undefined) {
    throw new Error("failed to spawn helper process for a dead pid");
  }
  await new Promise<void>((resolve) => {
    child.once("exit", () => resolve());
  });
  return pid;
}

let tmp: string;
let prevHome: string | undefined;
let prevGdaHome: string | undefined;

beforeEach(() => {
  tmp = makeTempDir(`${RUN_TAG}-`);
  prevHome = process.env.GODOT_AUTOPILOT_CLI_HOME;
  prevGdaHome = process.env.GODOT_AUTOPILOT_HOME;
  process.env.GODOT_AUTOPILOT_CLI_HOME = tmp;
  // 插件实例索引落在集中根下，隔离到临时目录，避免读到本机真实实例
  process.env.GODOT_AUTOPILOT_HOME = tmp;
});

afterEach(async () => {
  try {
    await killAllRegistered();
    await killOrphanFakeGodot();
    await removeDirWithRetry(tmp);
  } catch (error) {
    process.stderr.write(`[cleanup] afterEach failed: ${String(error)}\n`);
  } finally {
    if (prevHome === undefined) {
      delete process.env.GODOT_AUTOPILOT_CLI_HOME;
    } else {
      process.env.GODOT_AUTOPILOT_CLI_HOME = prevHome;
    }
    if (prevGdaHome === undefined) {
      delete process.env.GODOT_AUTOPILOT_HOME;
    } else {
      process.env.GODOT_AUTOPILOT_HOME = prevGdaHome;
    }
  }
}, HOOK_TIMEOUT_MS);

async function killAllRegistered(): Promise<void> {
  try {
    for (const entry of loadRegistry().instances) {
      await killPid(entry.pid);
    }
  } catch {
  }
}

async function killOrphanFakeGodot(): Promise<void> {
  if (fakeGodotExe === undefined) return;
  if (process.platform !== "win32") return;
  await killImage(path.basename(fakeGodotExe));
}

function writeEntry(entry: InstanceEntry): void {
  let instances: InstanceEntry[] = [];
  try {
    const raw = fs.readFileSync(path.join(stateDir(), "cli-instances.json"), "utf8");
    instances = (JSON.parse(raw) as { instances?: InstanceEntry[] }).instances ?? [];
  } catch {
  }
  fs.writeFileSync(
    path.join(stateDir(), "cli-instances.json"),
    JSON.stringify({ version: 1, instances: [...instances, entry] }, null, 2),
  );
}

function makeEntry(overrides: Partial<InstanceEntry> = {}): InstanceEntry {
  const pid = overrides.pid ?? 999999;
  const observed = processStartTime(pid);
  return {
    id: `p${pid}`,
    project: tmp,
    port: 9527,
    pid,
    startedAt: new Date(observed ?? Date.now()).toISOString(),
    headless: true,
    godot: "godot",
    log: path.join(tmp, "editor.log"),
    ...overrides,
  };
}

function makeProjectDir(): string {
  const dir = path.join(tmp, "proj");
  fs.mkdirSync(dir, { recursive: true });
  return dir;
}

function registeredInstances(): InstanceEntry[] {
  return loadRegistry().instances;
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

let fakeGodotDir: string;
let fakeGodotExe: string | undefined;
let fakeReportPath: string;

const FAKE_GODOT_SOURCE = `const fs = require("node:fs");
const net = require("node:net");
const pathModule = require("node:path");
const reportPath = process.env.GDA_FAKE_GODOT_REPORT;
function loadReport() {
  if (!reportPath) return null;
  try { return JSON.parse(fs.readFileSync(reportPath, "utf8")); } catch { return null; }
}
function saveReport(r) {
  if (!reportPath) return;
  try { fs.writeFileSync(reportPath, JSON.stringify(r, null, 2)); } catch (error) {
    console.error("[fake-godot] cannot write the report to " + reportPath + ": " + String(error));
    process.exit(1);
  }
}
function writePluginInstances(home, port) {
  const dir = pathModule.join(home, ".godot-autopilot", "projects", "fixture", "instances");
  fs.mkdirSync(dir, { recursive: true });
  fs.writeFileSync(pathModule.join(dir, "fake-" + process.pid + ".json"), JSON.stringify({
    instance_id: "fake-" + process.pid,
    port: port,
    pid: process.pid,
    project_path: argv[argv.indexOf("--path") + 1] ?? "",
    endpoints: {
      ipc: { kind: "tcp", host: "127.0.0.1", port: port, token: "fake-ipc-token", protocol: "gda-ipc-v1", framing: "length-prefixed-json", auth: "token", version: 1 }
    },
    started_at: Date.now(),
    version: "0.3.7-dev"
  }));
}
const argv = process.argv.slice(2);
const noListen = process.env.GDA_FAKE_GODOT_NO_LISTEN === "1";
const prevReport = loadReport();
const report = {
  pid: process.pid,
  argv: argv,
  env: {
    GODOT_AUTOPILOT_PORT: process.env.GODOT_AUTOPILOT_PORT ?? null,
    GDA_FORCE_HEADLESS: process.env.GDA_FORCE_HEADLESS ?? null
  },
  import: prevReport?.import ?? null,
  calls: [],
  at: new Date().toISOString()
};
if (argv.includes("--import")) {
  saveReport({ ...report, import: { at: new Date().toISOString(), path: argv[argv.indexOf("--path") + 1] ?? null } });
  process.exit(0);
}
saveReport(report);
if (process.env.GDA_FAKE_GODOT_EXIT === "1") process.exit(3);
if (noListen) { setTimeout(() => {}, 30000); } else {
  const requested = Number(process.env.GODOT_AUTOPILOT_PORT ?? "0");
  let port = requested > 0 ? requested : 9530 + (process.pid % 70);
  const fakeHome = process.env.GODOT_AUTOPILOT_HOME ?? "";
  const register = () => { if (fakeHome !== "") writePluginInstances(fakeHome, port); };
  const server = net.createServer((socket) => {
    let buffer = Buffer.alloc(0);
    socket.on("data", (chunk) => {
      buffer = Buffer.concat([buffer, chunk]);
      while (buffer.length >= 4) {
        const size = buffer.readUInt32BE(0);
        if (size > 4 * 1024 * 1024 || buffer.length < 4 + size) return;
        const text = buffer.subarray(4, 4 + size).toString("utf8");
        buffer = buffer.subarray(4 + size);
        let body = {};
        try { body = JSON.parse(text); } catch {}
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
        if (body.kind === "request") {
          const params = Array.isArray(body.params) ? body.params : [];
          const toolParam = params.find((entry) => entry && entry.key === "tool");
          const toolName = toolParam ? toolParam.value : body.method;
          report.calls.push({ method: body.method, name: toolName, direct: true });
          saveReport(report);
          if (process.env.GDA_FAKE_GODOT_PING_FAIL === "1" && toolName === "ping") {
            respond({ v: 1, kind: "response", id: body.id, status: "error", error: 9, error_message: "mock ping failure", params: [] });
            continue;
          }
          const result = JSON.stringify({ payload: { ok: true }, task_id: "", request_id: body.id });
          respond({ v: 1, kind: "response", id: body.id, request_id: body.id, instance_id: "", method: body.method, status: "ok", error: 0, error_message: "", params: [{ key: "result", value: result }] });
          continue;
        }
        if (body.method === "initialize") {
          respond({ jsonrpc: "2.0", id: body.id, result: { protocolVersion: "1", capabilities: {}, serverInfo: { name: "fake", version: "0.3.7-dev" } } });
        }
      }
    });
  });
  server.on("error", (error) => {
    if (error && error.code === "EADDRINUSE" && port < 9599) {
      port += 1;
      setTimeout(() => server.listen(port, "127.0.0.1"), 20);
    }
  });
  server.listen(port, "127.0.0.1", register);
}
`;

beforeAll(async () => {
  fakeGodotDir = makeTempDir(`${RUN_TAG}-fake-godot-`);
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
  if (!fs.existsSync(fakeGodotExe)) {
    throw new Error(`fake godot executable missing after the build: ${fakeGodotExe}`);
  }
  if (process.platform !== "win32") {
    fs.chmodSync(fakeGodotExe, 0o755);
  }
  fakeReportPath = path.join(fakeGodotDir, "report.json");
  preflightFakeGodot();
}, HOOK_TIMEOUT_MS);

// 预检把「假编辑器能否启动并写出报告」的完整原因提前暴露：写不进去时抛出带完整
// stdout/stderr 的错误，而不是让 14 个 start 用例各自收到一句被截断的日志尾。
function preflightFakeGodot(): void {
  const exe = fakeGodotExe;
  if (exe === undefined) {
    throw new Error("fake godot executable was not built");
  }
  fs.rmSync(fakeReportPath, { force: true });
  const probe = spawnSync(exe, ["--headless", "--import", "--path", fakeGodotDir], {
    env: { ...process.env, GDA_FAKE_GODOT_REPORT: fakeReportPath },
    encoding: "utf8",
    timeout: 30_000,
  });
  const output = `${probe.stdout ?? ""}${probe.stderr ?? ""}`.trim();
  const suffix = output === "" ? "" : `: ${output}`;
  if (probe.error !== undefined) {
    throw new Error(`fake godot preflight could not start ${exe}: ${probe.error.message}`);
  }
  if (probe.status !== 0) {
    throw new Error(`fake godot preflight failed (exit ${probe.status ?? "unknown"})${suffix}`);
  }
  if (!fs.existsSync(fakeReportPath)) {
    throw new Error(`fake godot preflight did not create the report file at ${fakeReportPath}${suffix}`);
  }
  try {
    JSON.parse(fs.readFileSync(fakeReportPath, "utf8"));
  } catch (error) {
    throw new Error(
      `fake godot preflight wrote an unreadable report at ${fakeReportPath}: ${String(error)}${suffix}`,
    );
  }
  fs.rmSync(fakeReportPath, { force: true });
}

afterAll(async () => {
  const prevCliHome = process.env.GODOT_AUTOPILOT_CLI_HOME;
  const cleanupHome = makeTempDir(`${RUN_TAG}-cleanup-`);
  try {
    process.env.GODOT_AUTOPILOT_CLI_HOME = cleanupHome;
    await killAllRegistered();
    await killOrphanFakeGodot();
    await removeDirWithRetry(fakeGodotDir);
  } catch (error) {
    process.stderr.write(`[cleanup] afterAll failed: ${String(error)}\n`);
  } finally {
    if (prevCliHome === undefined) {
      delete process.env.GODOT_AUTOPILOT_CLI_HOME;
    } else {
      process.env.GODOT_AUTOPILOT_CLI_HOME = prevCliHome;
    }
    await removeDirWithRetry(cleanupHome);
  }
}, HOOK_TIMEOUT_MS);

type FakeReport = NonNullable<ReturnType<typeof readReport>>;

function readReport(): { pid: number; argv: string[]; env: Record<string, string | null>; import: unknown; calls: { method: string; name: string | null; direct: boolean }[] } | null {
  if (!fs.existsSync(fakeReportPath)) return null;
  return JSON.parse(fs.readFileSync(fakeReportPath, "utf8"));
}

async function reportWhen(probe: (report: FakeReport) => boolean, timeoutMs = 2000): Promise<boolean> {
  return waitFor(() => {
    const report = readReport();
    return report !== null && probe(report);
  }, timeoutMs);
}

async function waitForInstances(count: number): Promise<InstanceEntry[]> {
  await waitFor(() => registeredInstances().length === count);
  return registeredInstances();
}

async function startFake(opts: { headless?: boolean; play?: boolean; noImport?: boolean; portText?: string; waitText?: string; projectDir?: string; noListen?: boolean; resetReport?: boolean; pingFail?: boolean }) {
  process.env.GDA_FAKE_GODOT_REPORT = fakeReportPath;
  if (opts.noListen === true) {
    process.env.GDA_FAKE_GODOT_NO_LISTEN = "1";
  }
  if (opts.pingFail === true) {
    process.env.GDA_FAKE_GODOT_PING_FAIL = "1";
  } else {
    delete process.env.GDA_FAKE_GODOT_PING_FAIL;
  }
  if (opts.resetReport !== false) {
    fs.rmSync(fakeReportPath, { force: true });
  }
  const previousPort = process.env.GODOT_AUTOPILOT_PORT;
  if (opts.portText !== undefined) {
    process.env.GODOT_AUTOPILOT_PORT = opts.portText;
  }
  const projectDir = opts.projectDir ?? makeProjectDir();
  try {
    return await captureStdout(() =>
      runStart([], {
        project: projectDir,
        godot: fakeGodotExe!,
        noImport: opts.noImport ?? true,
        headless: opts.headless ?? true,
        play: opts.play ?? false,
        waitText: opts.waitText ?? START_WAIT_TEXT,
      }),
    );
  } finally {
    if (previousPort === undefined) {
      delete process.env.GODOT_AUTOPILOT_PORT;
    } else {
      process.env.GODOT_AUTOPILOT_PORT = previousPort;
    }
  }
}

describe.serial("list", () => {
  test("空登记输出 [] 且 exit 0", async () => {
    const { code, stdout } = await captureStdout(() => runList([], {}));
    expect(code).toBe(ExitCode.Success);
    expect((JSON.parse(stdout) as { data: unknown }).data).toEqual([]);
  });

  test("只输出存活实例并标注 live", async () => {
    const runner = spawn(process.execPath, ["-e", "setTimeout(()=>{},20000)"], { stdio: "ignore" });
    const dead = await deadPid();
    expect(isAlive(dead)).toBe(false);
    try {
      writeEntry(makeEntry({ id: `p${runner.pid}`, pid: runner.pid, project: path.join(tmp, "a") }));
      writeEntry(makeEntry({ id: "pdead", pid: dead, project: path.join(tmp, "b") }));
      const { code, stdout } = await captureStdout(() => runList([], {}));
      expect(code).toBe(ExitCode.Success);
      const parsed = (JSON.parse(stdout) as { data: Array<Record<string, unknown>> }).data;
      expect(parsed).toHaveLength(1);
      expect(parsed[0].id).toBe(`p${runner.pid}`);
      expect(parsed[0].live).toBe(true);
      for (const key of ["id", "project", "port", "pid", "headless", "startedAt", "live"]) {
        expect(key in parsed[0]).toBe(true);
      }
    } finally {
      stopForce(runner.pid!);
      await waitDead(runner.pid!);
    }
  });

  test("--pretty 输出缩进多行", async () => {
    const runner = spawn(process.execPath, ["-e", "setTimeout(()=>{},20000)"], { stdio: "ignore" });
    try {
      writeEntry(makeEntry({ id: `p${runner.pid}`, pid: runner.pid, project: tmp }));
      const { code, stdout } = await captureStdout(() => runList([], { pretty: true }));
      expect(code).toBe(ExitCode.Success);
      expect(stdout).toContain("\n  ");
      expect(stdout).toContain(`"id": "p${runner.pid}"`);
    } finally {
      stopForce(runner.pid!);
      await waitDead(runner.pid!);
    }
  });
});

describe("start", () => {
  test("headless 启动写入登记并探测就绪", async () => {
    const projectDir = makeProjectDir();
    const { code } = await startFake({ projectDir, headless: true, noImport: true });
    expect(code).toBe(ExitCode.Success);

    const instances = await waitForInstances(1);
    expect(instances).toHaveLength(1);
    const entry = instances[0];
    expect(entry.id).toMatch(/^p\d+$/);
    expect(entry.pid).toBeGreaterThan(0);
    expect(entry.port).toBeGreaterThanOrEqual(9530);
    expect(entry.port).toBeLessThanOrEqual(9599);
    expect(entry.headless).toBe(true);
    expect(entry.project).toBe(path.resolve(projectDir));
    expect(entry.godot).toBe(fakeGodotExe!);
    expect(entry.log).toBe(path.join(stateDir(), "logs", `${entry.id}.log`));
    expect(fs.existsSync(entry.log)).toBe(true);

    expect(await reportWhen((r) => r.argv.includes("--path"))).toBe(true);
    const report = readReport();
    expect(report).not.toBeNull();
    expect(report!.env.GODOT_AUTOPILOT_PORT).toBeNull();
    expect(report!.env.GDA_FORCE_HEADLESS).toBe("1");
    expect(report!.argv).toContain("--headless");
    expect(report!.argv).toContain("--editor");
    expect(report!.argv).toContain("--path");
    expect(report!.calls.every((c) => c.direct === true)).toBe(true);
  }, TEST_TIMEOUT_MS);

  test("ping 直达探测 1s 内就绪", async () => {
    const projectDir = makeProjectDir();
    const start = Date.now();
    const { code } = await startFake({ projectDir, headless: true, noImport: true, waitText: "1" });
    const elapsed = Date.now() - start;
    expect(code).toBe(ExitCode.Success);
    expect(elapsed).toBeLessThan(START_READY_MAX_MS);
  }, TEST_TIMEOUT_MS);

  test("同工程已有活跃实例时拒绝启动并给出端口、进程号与可操作提示", async () => {
    const projectDir = makeProjectDir();
    const first = await startFake({ projectDir, headless: true });
    expect(first.code).toBe(ExitCode.Success);
    const instances = await waitForInstances(1);
    expect(instances).toHaveLength(1);
    const running = instances[0];

    const second = await startFake({ projectDir, headless: true, resetReport: false });
    expect(second.code).toBe(ExitCode.Transport);
    expect(second.stderr).toContain("already has a live Godot Autopilot instance");
    expect(second.stderr).toContain(`port ${running.port}`);
    expect(second.stderr).toContain(`pid ${running.pid}`);
    expect(second.stderr).toContain("gda stop --project");
    expect(second.stderr).toContain("GODOT_AUTOPILOT_ALLOW_MULTI_INSTANCE");
    expect((await waitForInstances(1))).toHaveLength(1);
  }, TEST_TIMEOUT_MS);

  test("未知多实例取值拒绝第二实例", async () => {
    const projectDir = makeProjectDir();
    const first = await startFake({ projectDir, headless: true });
    expect(first.code).toBe(ExitCode.Success);
    await waitForInstances(1);

    const previousAllow = process.env[MULTI_INSTANCE_ENV];
    process.env[MULTI_INSTANCE_ENV] = "garbage";
    try {
      const second = await startFake({ projectDir, headless: true, resetReport: false });
      expect(second.code).toBe(ExitCode.Transport);
      expect(second.stderr).toContain("refusing to start");
      expect(second.stderr).toContain(MULTI_INSTANCE_ENV);
      expect(await waitForInstances(1)).toHaveLength(1);
    } finally {
      if (previousAllow === undefined) delete process.env[MULTI_INSTANCE_ENV];
      else process.env[MULTI_INSTANCE_ENV] = previousAllow;
    }
  }, TEST_TIMEOUT_MS);

  test("带空白大写 TRUE 允许第二实例", async () => {
    const projectDir = makeProjectDir();
    const first = await startFake({ projectDir, headless: true });
    expect(first.code).toBe(ExitCode.Success);
    await waitForInstances(1);

    const previousAllow = process.env[MULTI_INSTANCE_ENV];
    process.env[MULTI_INSTANCE_ENV] = " \tTRUE\r\n";
    try {
      const second = await startFake({ projectDir, headless: true, resetReport: false });
      expect(second.code).toBe(ExitCode.Success);
      expect(second.stderr).toContain(`starting anyway because ${MULTI_INSTANCE_ENV} is set`);
      expect(await waitForInstances(2)).toHaveLength(2);
    } finally {
      if (previousAllow === undefined) delete process.env[MULTI_INSTANCE_ENV];
      else process.env[MULTI_INSTANCE_ENV] = previousAllow;
    }
  }, TEST_TIMEOUT_MS);

  test("无活跃实例时正常启动且不给出冲突提示", async () => {
    const projectDir = makeProjectDir();
    const { code, stderr } = await startFake({ projectDir, headless: true });
    expect(code).toBe(ExitCode.Success);
    expect(stderr).not.toContain("already has a live Godot Autopilot instance");
    const instances = await waitForInstances(1);
    expect(instances).toHaveLength(1);
  }, TEST_TIMEOUT_MS);

  test("同工程显式多实例时保留两个登记并给出冲突提示", async () => {
    const projectDir = makeProjectDir();
    const first = await startFake({ projectDir, headless: true });
    expect(first.code).toBe(ExitCode.Success);
    const running = (await waitForInstances(1))[0];
    const previousAllow = process.env[MULTI_INSTANCE_ENV];
    process.env[MULTI_INSTANCE_ENV] = "1";
    try {
      const second = await startFake({ projectDir, headless: true, portText: "9571", resetReport: false });
      expect(second.code).toBe(ExitCode.Success);
      expect(second.stderr).toContain("already has a live Godot Autopilot instance");
      expect(second.stderr).toContain(`port ${running.port}`);
      expect(second.stderr).toContain(`starting anyway because ${MULTI_INSTANCE_ENV} is set`);
      expect(second.stderr).not.toContain("refusing to start");
      const instances = await waitForInstances(2);
      expect(instances.map((e) => e.port)).toContain(9571);
    } finally {
      if (previousAllow === undefined) delete process.env[MULTI_INSTANCE_ENV];
      else process.env[MULTI_INSTANCE_ENV] = previousAllow;
    }
  }, TEST_TIMEOUT_MS);

  test("显式指定端口与既有实例同端口时提示端口已被占用", async () => {
    const projectDir = makeProjectDir();
    const first = await startFake({ projectDir, headless: true, portText: "9572" });
    expect(first.code).toBe(ExitCode.Success);
    const running = (await waitForInstances(1))[0];
    expect(running.port).toBe(9572);

    const second = await startFake({ projectDir, headless: true, portText: "9572", resetReport: false });
    expect(second.stderr).toContain("already has a live Godot Autopilot instance");
    expect(second.stderr).toContain(`port ${running.port}`);
    expect(second.code).toBe(ExitCode.Transport);
    expect((await waitForInstances(1))).toHaveLength(1);
  }, TEST_TIMEOUT_MS);

  test("默认执行 import 预步，--no-import 跳过", async () => {
    const withImport = await startFake({ headless: true, noImport: false });
    expect(withImport.code).toBe(ExitCode.Success);
    expect(await reportWhen((r) => r.import !== null)).toBe(true);
    expect(readReport()!.import).not.toBeNull();
    await killAllRegistered();

    const withoutImport = await startFake({ headless: true, noImport: true });
    expect(withoutImport.code).toBe(ExitCode.Success);
    expect(await reportWhen((r) => r.import === null)).toBe(true);
    expect(readReport()!.import).toBeNull();
  }, TEST_TIMEOUT_MS);

  test("--play 就绪后调用 play_editor_current_scene", async () => {
    const { code } = await startFake({ headless: true, play: true });
    expect(code).toBe(ExitCode.Success);
    expect(await reportWhen((r) => r.calls.some((c) => c.name === "play_editor_current_scene"))).toBe(true);
    const report = readReport();
    expect(report!.calls.some((c) => c.name === "play_editor_current_scene")).toBe(true);
  }, TEST_TIMEOUT_MS);

  test("端口被占用时自动跳过选择下一个", async () => {
    const blocker = net.createServer();
    await new Promise<void>((resolve) => blocker.listen(9530, "127.0.0.1", resolve));
    try {
      const { code } = await startFake({ headless: true });
      expect(code).toBe(ExitCode.Success);
      const instances = await waitForInstances(1);
      expect(instances).toHaveLength(1);
      expect(instances[0].port).not.toBe(9530);
    } finally {
      await new Promise<void>((resolve) => blocker.close(() => resolve()));
    }
  }, TEST_TIMEOUT_MS);

  test("显式 --port 直接使用", async () => {
    const { code } = await startFake({ headless: true, portText: "9567" });
    expect(code).toBe(ExitCode.Success);
    expect((await waitForInstances(1))[0].port).toBe(9567);
  }, TEST_TIMEOUT_MS);

  test("非 headless 不注入无头环境", async () => {
    const { code } = await startFake({ headless: false });
    expect(code).toBe(ExitCode.Success);
    expect(await waitFor(() => readReport() !== null)).toBe(true);
    const report = readReport();
    expect(report!.env.GDA_FORCE_HEADLESS).toBeNull();
    expect(report!.argv).not.toContain("--headless");
  }, TEST_TIMEOUT_MS);

  test("就绪超时返回 exit 2、终止编辑器、清 pending 日志且不登记", async () => {
    process.env.GDA_FAKE_GODOT_REPORT = fakeReportPath;
    process.env.GDA_FAKE_GODOT_NO_LISTEN = "1";
    fs.rmSync(fakeReportPath, { force: true });
    try {
      const { code, stderr } = await captureStdout(() =>
        runStart([], {
          project: makeProjectDir(),
          godot: fakeGodotExe!,
          noImport: true,
          headless: true,
          waitText: "0.1",
        }),
      );
      expect(code).toBe(ExitCode.Transport);
      expect(registeredInstances()).toHaveLength(0);

      const report = readReport();
      expect(report).not.toBeNull();
      // 编辑器可能在探测窗口内自行退出，终态措辞有 was terminated 与 had already exited 两个分支
      expect(stderr).toMatch(
        new RegExp(`the editor process \\(pid ${report!.pid}\\) (was terminated|had already exited)`),
      );
      expect(await waitFor(() => !isAlive(report!.pid), 5000)).toBe(true);

      const logsDir = path.join(stateDir(), "logs");
      const pending = fs.existsSync(logsDir) ? fs.readdirSync(logsDir).filter((n) => n.startsWith(".pending-")) : [];
      expect(pending).toHaveLength(0);
    } finally {
      delete process.env.GDA_FAKE_GODOT_NO_LISTEN;
      const report = readReport();
      if (report !== null) {
        await killPid(report.pid);
      }
    }
  }, TEST_TIMEOUT_MS);

  test("编辑器进程立即退出时不登记、清 pending 日志且不留残留", async () => {
    process.env.GDA_FAKE_GODOT_REPORT = fakeReportPath;
    process.env.GDA_FAKE_GODOT_EXIT = "1";
    fs.rmSync(fakeReportPath, { force: true });
    try {
      const { code, stderr } = await captureStdout(() =>
        runStart([], {
          project: makeProjectDir(),
          godot: fakeGodotExe!,
          noImport: true,
          headless: true,
          waitText: "0.2",
        }),
      );
      expect(code).toBe(ExitCode.Transport);
      expect(registeredInstances()).toHaveLength(0);

      const report = readReport();
      expect(report).not.toBeNull();
      expect(stderr).toContain(`the editor process (pid ${report!.pid})`);
      expect(await waitFor(() => !isAlive(report!.pid), 5000)).toBe(true);

      const logsDir = path.join(stateDir(), "logs");
      const pending = fs.existsSync(logsDir) ? fs.readdirSync(logsDir).filter((n) => n.startsWith(".pending-")) : [];
      expect(pending).toHaveLength(0);
    } finally {
      delete process.env.GDA_FAKE_GODOT_EXIT;
      const report = readReport();
      if (report !== null) {
        await killPid(report.pid);
      }
    }
  }, TEST_TIMEOUT_MS);

  test("就绪探测失败时终止进程、清理 pending 日志且不登记", async () => {
    const { code, stderr } = await startFake({
      headless: true,
      noImport: true,
      waitText: "0.2",
      noListen: true,
    });
    expect(code).toBe(ExitCode.Transport);
    expect(stderr).toMatch(/the editor process \(pid \d+\) (was terminated|had already exited)/);
    expect(registeredInstances()).toHaveLength(0);

    const report = readReport();
    expect(report).not.toBeNull();
    expect(stderr).toContain(`the editor process (pid ${report!.pid})`);
    expect(await waitFor(() => !isAlive(report!.pid), 5000)).toBe(true);

    const logsDir = path.join(stateDir(), "logs");
    const pending = fs.existsSync(logsDir) ? fs.readdirSync(logsDir).filter((n) => n.startsWith(".pending-")) : [];
    expect(pending).toHaveLength(0);
  }, TEST_TIMEOUT_MS);
});

describe.serial("stop", () => {
  test("未命中提示 gda list 且 exit 2", async () => {
    const { code, stderr } = await captureStdout(() => runStop(["nope"], {}));
    expect(code).toBe(ExitCode.Transport);
    expect(stderr).toContain("gda list");
  });

  test("缺少 id 与 project 报用法错误", async () => {
    const { code } = await captureStdout(() => runStop([], {}));
    expect(code).toBe(ExitCode.Usage);
  });

  test("优雅停止失败不静默升级，提示 --force-stop 且保留登记", async () => {
    // 平台无关的「杀不掉」进程：POSIX 上显式忽略 SIGTERM（Windows 上 taskkill 无 /F
    // 本就不终止控制台进程），两平台均稳定落入优雅停止失败分支
    const runner = { pid: await sigtermIgnoringPid() };
    try {
      writeEntry(makeEntry({ id: `p${runner.pid}`, pid: runner.pid, project: makeProjectDir(), headless: false }));
      const { code, stderr, stdout } = await captureStdout(() => runStop([`p${runner.pid}`], { waitText: "1" }));
      expect(code).toBe(ExitCode.Transport);
      expect(stderr).toContain("--force-stop");
      expect((JSON.parse(stdout) as { data: { ok: boolean } }).data.ok).toBe(false);
      expect(isAlive(runner.pid)).toBe(true);
      expect(registeredInstances()).toHaveLength(1);
    } finally {
      stopForce(runner.pid);
      await waitDead(runner.pid);
    }
  }, TEST_TIMEOUT_MS);

  test("--force-stop 终止进程并清理登记", async () => {
    const runner = spawn(process.execPath, ["-e", "setTimeout(()=>{},20000)"], { stdio: "ignore" });
    const pid = runner.pid!;
    writeEntry(makeEntry({ id: `p${pid}`, pid, project: makeProjectDir() }));
    const { code, stdout } = await captureStdout(() => runStop([`p${pid}`], { force: true }));
    expect(code).toBe(ExitCode.Success);
    expect((JSON.parse(stdout) as { data: { ok: boolean } }).data.ok).toBe(true);
    expect(isAlive(pid)).toBe(false);
    expect(registeredInstances()).toHaveLength(0);
  }, TEST_TIMEOUT_MS);

  test("陈旧登记复用 pid 时拒绝停止且保留登记与进程", async () => {
    const runner = spawn(process.execPath, ["-e", "setTimeout(()=>{},20000)"], { stdio: "ignore" });
    const pid = runner.pid!;
    try {
      writeEntry(makeEntry({ id: `p${pid}`, pid, project: makeProjectDir(), startedAt: "2020-01-01T00:00:00.000Z" }));
      const { code, stderr, stdout } = await captureStdout(() => runStop([`p${pid}`], { force: true }));
      expect(code).toBe(ExitCode.ConfirmationRequired);
      expect(stderr).toContain("--force-any");
      expect(stdout.trim()).toBe("");
      expect(isAlive(pid)).toBe(true);
      expect(registeredInstances()).toHaveLength(1);
    } finally {
      stopForce(pid);
      await waitDead(pid);
    }
  }, TEST_TIMEOUT_MS);

  test("陈旧登记即使端点存活也拒绝停止", async () => {
    const runner = spawn(process.execPath, ["-e", "setTimeout(()=>{},20000)"], { stdio: "ignore" });
    const pid = runner.pid!;
    const server = net.createServer();
    await new Promise<void>((resolve) => server.listen(0, "127.0.0.1", resolve));
    const address = server.address();
    const port = typeof address === "object" && address !== null ? address.port : 0;
    try {
      writeEntry(makeEntry({ id: `p${pid}`, pid, project: makeProjectDir(), port, startedAt: "2020-01-01T00:00:00.000Z" }));
      const { code, stderr } = await captureStdout(() => runStop([`p${pid}`], { force: true }));
      expect(code).toBe(ExitCode.ConfirmationRequired);
      expect(stderr).toContain("--force-any");
      expect(isAlive(pid)).toBe(true);
      expect(registeredInstances()).toHaveLength(1);
    } finally {
      await new Promise<void>((resolve) => server.close(() => resolve()));
      stopForce(pid);
      await waitDead(pid);
    }
  }, TEST_TIMEOUT_MS);

  test("统一时间源登记的正常实例可停止", async () => {
    const runner = spawn(process.execPath, ["-e", "setTimeout(()=>{},20000)"], { stdio: "ignore" });
    const pid = runner.pid!;
    const observed = processStartTime(pid);
    expect(observed).not.toBeNull();
    writeEntry(makeEntry({ id: `p${pid}`, pid, project: makeProjectDir(), startedAt: new Date(observed!).toISOString() }));
    const { code, stdout } = await captureStdout(() => runStop([`p${pid}`], { force: true }));
    expect(code).toBe(ExitCode.Success);
    expect((JSON.parse(stdout) as { data: { ok: boolean } }).data.ok).toBe(true);
    expect(isAlive(pid)).toBe(false);
    expect(registeredInstances()).toHaveLength(0);
  }, TEST_TIMEOUT_MS);

  test("无法验证身份时必须 force-any 才发送信号", async () => {
    const runner = spawn(process.execPath, ["-e", "setTimeout(()=>{},20000)"], { stdio: "ignore" });
    const pid = runner.pid!;
    try {
      writeEntry(makeEntry({ id: `p${pid}`, pid, project: makeProjectDir(), startedAt: "not-a-time" }));
      const denied = await captureStdout(() => runStop([`p${pid}`], { force: true }));
      expect(denied.code).toBe(ExitCode.ConfirmationRequired);
      expect(denied.stderr).toContain("--force-any");
      expect(isAlive(pid)).toBe(true);
      expect(registeredInstances()).toHaveLength(1);
      const allowed = await captureStdout(() => runStop([`p${pid}`], { force: true, forceAny: true }));
      expect(allowed.code).toBe(ExitCode.Success);
      expect(isAlive(pid)).toBe(false);
      expect(registeredInstances()).toHaveLength(0);
    } finally {
      stopForce(pid);
      await waitDead(pid);
    }
  }, TEST_TIMEOUT_MS);

  test("进程已死时直接清理登记", async () => {
    const runner = spawn(process.execPath, ["-e", "setTimeout(()=>{},20000)"], { stdio: "ignore" });
    const pid = runner.pid!;
    stopForce(pid);
    await waitDead(pid);
    writeEntry(makeEntry({ id: `p${pid}`, pid, project: makeProjectDir() }));
    const { code } = await captureStdout(() => runStop([`p${pid}`], {}));
    expect(code).toBe(ExitCode.Success);
    expect(registeredInstances()).toHaveLength(0);
  }, TEST_TIMEOUT_MS);

  test("--project 按工程路径定位实例", async () => {
    const runner = spawn(process.execPath, ["-e", "setTimeout(()=>{},20000)"], { stdio: "ignore" });
    const projectDir = makeProjectDir();
    writeEntry(makeEntry({ id: `p${runner.pid}`, pid: runner.pid, project: path.resolve(projectDir) }));
    const { code } = await captureStdout(() => runStop([], { project: projectDir, force: true }));
    expect(code).toBe(ExitCode.Success);
    expect(isAlive(runner.pid!)).toBe(false);
    expect(registeredInstances()).toHaveLength(0);
  }, TEST_TIMEOUT_MS);

  test("--id 终止登记实例并清理登记", async () => {
    const runner = spawn(process.execPath, ["-e", "setTimeout(()=>{},20000)"], { stdio: "ignore" });
    const pid = runner.pid!;
    writeEntry(makeEntry({ id: `p${pid}`, pid, port: 9601, project: makeProjectDir() }));
    const { code, stdout } = await captureStdout(() => runStop([], { id: `p${pid}`, force: true }));
    expect(code).toBe(ExitCode.Success);
    expect((JSON.parse(stdout) as { data: { ok: boolean } }).data.ok).toBe(true);
    expect(isAlive(pid)).toBe(false);
    expect(registeredInstances()).toHaveLength(0);
  }, TEST_TIMEOUT_MS);

  test("--port 不再支持，stop 报用法错误", async () => {
    const { code, stdout } = await captureStdout(() => runStop([], { portText: "9602", force: true }));
    expect(code).toBe(ExitCode.Usage);
    expect(stdout).not.toContain("ok:true");
  }, TEST_TIMEOUT_MS);

  test("--port 无登记实例时报用法错误且不输出 ok:true", async () => {
    const { code, stdout, stderr } = await captureStdout(() => runStop([], { portText: "9603" }));
    expect(code).toBe(ExitCode.Usage);
    expect(stdout.trim()).toBe("");
    expect(stderr).toContain("--port 不再支持");
  }, TEST_TIMEOUT_MS);

  test("--id 与 --port 互斥报用法错误", async () => {
    const { code, stderr } = await captureStdout(() => runStop([], { id: "p1", portText: "9604" }));
    expect(code).toBe(ExitCode.Usage);
    expect(stderr).toContain("use only one of");
  }, TEST_TIMEOUT_MS);

  test("位置 id 与 --id 互斥报用法错误", async () => {
    const { code, stderr } = await captureStdout(() => runStop(["p1"], { id: "p1" }));
    expect(code).toBe(ExitCode.Usage);
    expect(stderr).toContain("use only one of");
  }, TEST_TIMEOUT_MS);

  test("含 .. 的相对 --project 在寻址链与 stop 下解析到同一实例", async () => {
    const projectDir = path.join(tmp, "proj", "nested");
    fs.mkdirSync(projectDir, { recursive: true });
    const relative = path.relative(process.cwd(), projectDir);
    if (path.isAbsolute(relative)) {
      return;
    }
    const runner = spawn(process.execPath, ["-e", "setTimeout(()=>{},20000)"], { stdio: "ignore" });
    const pid = runner.pid!;
    writeEntry(makeEntry({ id: `p${pid}`, pid, port: 9605, project: path.resolve(projectDir) }));
    const messy = `sub${path.sep}..${path.sep}${relative}`;

    const target = resolveTarget({ project: messy }, { findById, findLiveByProject });
    expect(target.source).toBe("project");
    expect(target.instance?.id).toBe(`p${pid}`);

    const { code } = await captureStdout(() => runStop([], { project: messy, force: true }));
    expect(code).toBe(ExitCode.Success);
    expect(isAlive(pid)).toBe(false);
    expect(registeredInstances()).toHaveLength(0);
  }, TEST_TIMEOUT_MS);
});

describe.serial("logs", () => {
  test("默认输出全部行，--tail 截取末 N 行", async () => {
    const logPath = path.join(tmp, "editor.log");
    fs.writeFileSync(logPath, "l1\nl2\nl3\nl4\nl5\n");
    writeEntry(makeEntry({ id: "plogs", log: logPath }));

    const all = await captureStdout(() => runLogs(["plogs"], {}));
    expect(all.code).toBe(ExitCode.Success);
    expect(all.stdout).toBe("l1\nl2\nl3\nl4\nl5\n");

    const tail = await captureStdout(() => runLogs(["plogs"], { tailText: "2" }));
    expect(tail.code).toBe(ExitCode.Success);
    expect(tail.stdout).toBe("l4\nl5\n");
  });

  test("实例未登记与日志文件缺失均报传输错误", async () => {
    const missing = await captureStdout(() => runLogs(["pnope"], {}));
    expect(missing.code).toBe(ExitCode.Transport);
    expect(missing.stderr).toContain("gda list");

    const logPath = path.join(tmp, "editor.log");
    writeEntry(makeEntry({ id: "pnolog", log: logPath }));
    const noFile = await captureStdout(() => runLogs(["pnolog"], {}));
    expect(noFile.code).toBe(ExitCode.Transport);
    expect(noFile.stderr).toContain("log file missing");
  });

  test("缺少 id 报用法错误", async () => {
    const { code } = await captureStdout(() => runLogs([], {}));
    expect(code).toBe(ExitCode.Usage);
  });
});

describe.serial("CLI 端到端", () => {
  function cliRoot(): string {
    return path.resolve(import.meta.dir, "..", "..");
  }

  test("gda list 空登记输出 [] 且 exit 0", () => {
    const result = spawnSync(process.execPath, ["cli/bin/gda.ts", "list"], {
      cwd: cliRoot(),
      env: { ...process.env, GODOT_AUTOPILOT_CLI_HOME: tmp },
      encoding: "utf8",
    });
    expect(result.status).toBe(ExitCode.Success);
    expect((JSON.parse(result.stdout) as { data: unknown }).data).toEqual([]);
  });

  test("gda stop nope 未命中 exit 2", () => {
    const result = spawnSync(process.execPath, ["cli/bin/gda.ts", "stop", "nope"], {
      cwd: cliRoot(),
      env: { ...process.env, GODOT_AUTOPILOT_CLI_HOME: tmp },
      encoding: "utf8",
    });
    expect(result.status).toBe(ExitCode.Transport);
    expect(result.stderr).toContain("gda list");
  });
});

describe.serial("T-08 命令树与 alias", () => {
  function cliRoot(): string {
    return path.resolve(import.meta.dir, "..", "..");
  }

  function invoke(args: string[]) {
    return spawnSync(process.execPath, ["cli/bin/gda.ts", ...args], {
      cwd: cliRoot(),
      env: { ...process.env, GODOT_AUTOPILOT_CLI_HOME: tmp, GODOT_AUTOPILOT_HOME: tmp },
      encoding: "utf8",
    });
  }

  test("gda editor list 空登记输出 []", () => {
    const result = invoke(["editor", "list"]);
    expect(result.status).toBe(ExitCode.Success);
    expect((JSON.parse(result.stdout) as { data: unknown }).data).toEqual([]);
  });

  test("gda editor status 无实例输出原生状态错误且无传输专属字段", () => {
    const result = invoke(["editor", "status"]);
    expect(result.status).toBe(ExitCode.Transport);
    const body = JSON.parse(result.stdout);
    expect(body.ok).toBe(false);
    for (const forbidden of ["http_url", "endpoint_url", "protocol_version", "server_info"]) {
      expect(Object.keys(body)).not.toContain(forbidden);
    }
  });

  test("gda editor stop 未命中 exit 2", () => {
    const result = invoke(["editor", "stop", "nope"]);
    expect(result.status).toBe(ExitCode.Transport);
  });

  test("projects 旧顶层 alias 仍可用", () => {
    const result = invoke(["projects"]);
    expect(result.status).toBe(ExitCode.Success);
    expect((JSON.parse(result.stdout) as { data: unknown }).data).toEqual([]);
  });

  test("ping 旧顶层 alias 帮助指向 editor ping", () => {
    const result = invoke(["ping", "--help"]);
    expect(result.status).toBe(ExitCode.Success);
    expect(result.stdout).toContain("Invoke: gda editor ping");
    expect(result.stdout).toContain("Subcommand: ping");
  });

  test("gda tool categories --offline 无缓存报传输错误", () => {
    const result = invoke(["tool", "categories", "--offline"]);
    expect(result.status).toBe(ExitCode.Transport);
    expect(result.stderr).toContain("offline catalog");
  });

  test("gda shell 缺少 --protocol ndjson 报用法错误", () => {
    const result = invoke(["shell", "run", "echo hi", "--protocol", "text"]);
    expect(result.status).toBe(ExitCode.Usage);
    expect(result.stderr).toContain("--protocol ndjson");
  });

  test("gda doctor --ci 输出稳定字段", () => {
    const result = invoke(["doctor", "--ci"]);
    expect(result.status).toBe(ExitCode.Success);
    const body = JSON.parse(result.stdout) as {
      schema_version: number;
      data: { mode: string; checks: Array<{ code: string; remediation: string }> };
    };
    expect(body.schema_version).toBe(1);
    expect(body.data.mode).toBe("ci");
    expect(Array.isArray(body.data.checks)).toBe(true);
    for (const check of body.data.checks) {
      expect(typeof check.code).toBe("string");
      expect(typeof check.remediation).toBe("string");
    }
  });
});


describe("start/restart 覆盖恢复（注入式零等待）", () => {
  test("start 零等待：登记写入且假编辑器收到 headless 与 path 参数", async () => {
    const projectDir = makeProjectDir();
    const { code } = await startFake({ projectDir, headless: true, noImport: true, waitText: "0" });
    expect(code).toBe(ExitCode.Success);
    const instances = registeredInstances();
    expect(instances).toHaveLength(1);
    expect(instances[0].id).toBe(`p${instances[0].pid}`);
    expect(instances[0].project).toBe(path.resolve(projectDir));
    expect(instances[0].headless).toBe(true);
    expect(fs.existsSync(instances[0].log)).toBe(true);
    expect(await reportWhen((report) => report.argv.includes("--headless"))).toBe(true);
    expect(readReport()!.argv).toContain("--path");
  });

  test("stop --port 不再支持且不输出成功", async () => {
    const { code, stdout } = await captureStdout(() => runStop([], { portText: "9602", force: true }));
    expect(code).toBe(ExitCode.Usage);
    expect(stdout).not.toContain("ok:true");
  });

  test("stop 无登记实例时对 --port 报错", async () => {
    const { code, stdout, stderr } = await captureStdout(() => runStop([], { portText: "9603" }));
    expect(code).toBe(ExitCode.Usage);
    expect(stdout.trim()).toBe("");
    expect(stderr).toContain("--port 不再支持");
  });

  test("stop 位置 id 与 --id 互斥", async () => {
    const { code, stderr } = await captureStdout(() => runStop(["p1"], { id: "p1" }));
    expect(code).toBe(ExitCode.Usage);
    expect(stderr).toContain("use only one of");
  });

  test("--id 与 --port 互斥", async () => {
    const { code, stderr } = await captureStdout(() => runStop([], { id: "p1", portText: "9604" }));
    expect(code).toBe(ExitCode.Usage);
    expect(stderr).toContain("use only one of");
  });
});