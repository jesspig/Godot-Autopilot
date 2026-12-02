import { afterEach, beforeEach, describe, expect, test } from "bun:test";
import { spawn } from "node:child_process";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import { CliError, ExitCode } from "../src/errors";
import { isAlive, stopForce } from "../src/process";
import {
  findById,
  findLiveByProject,
  loadRegistry,
  saveRegistry,
  stateDir,
  withLock,
  type InstanceEntry,
} from "../src/registry";
import { readRawEntries } from "../src/commands/registry-raw";

let tmp: string;
let prevHome: string | undefined;

beforeEach(() => {
  tmp = fs.mkdtempSync(path.join(os.tmpdir(), "gda-registry-test-"));
  prevHome = process.env.GODOT_AUTOPILOT_CLI_HOME;
  process.env.GODOT_AUTOPILOT_CLI_HOME = tmp;
});

afterEach(() => {
  if (prevHome === undefined) {
    delete process.env.GODOT_AUTOPILOT_CLI_HOME;
  } else {
    process.env.GODOT_AUTOPILOT_CLI_HOME = prevHome;
  }
  fs.rmSync(tmp, { recursive: true, force: true });
});

function makeEntry(overrides: Partial<InstanceEntry> = {}): InstanceEntry {
  return {
    id: "p999999",
    project: tmp,
    port: 9527,
    pid: 999999,
    startedAt: "2026-10-17T00:00:00.000Z",
    headless: false,
    godot: "godot",
    log: path.join(tmp, "editor.log"),
    ...overrides,
  };
}

function spawnLongRunner(): number {
  const child = spawn(process.execPath, ["-e", "setTimeout(()=>{},20000)"], { stdio: "ignore" });
  return child.pid!;
}

async function waitForDead(pid: number, timeoutMs = 12000): Promise<void> {
  const start = Date.now();
  while (Date.now() - start < timeoutMs) {
    if (!isAlive(pid)) return;
    await new Promise((r) => setTimeout(r, 100));
  }
  throw new Error(`process ${pid} still alive after ${timeoutMs}ms`);
}

describe.serial("stateDir", () => {
  test("返回 GODOT_AUTOPILOT_CLI_HOME 环境变量", () => {
    expect(stateDir()).toBe(tmp);
  });
});

describe.serial("loadRegistry 三态", () => {
  test("文件不存在返回空数据", () => {
    expect(loadRegistry()).toEqual({ version: 1, instances: [] });
  });

  test("损坏 JSON 抛 CliError(Transport)", () => {
    fs.writeFileSync(path.join(tmp, "cli-instances.json"), "{ not json");
    try {
      loadRegistry();
      expect.unreachable();
    } catch (e) {
      expect(e).toBeInstanceOf(CliError);
      expect((e as CliError).code).toBe(ExitCode.Transport);
      expect((e as CliError).message).toContain("cannot parse cli-instances.json");
    }
  });

  test("正常数据经 saveRegistry 往返", async () => {
    const pid = spawnLongRunner();
    try {
      saveRegistry({ version: 1, instances: [makeEntry({ id: `p${pid}`, pid })] });
      const loaded = loadRegistry();
      expect(loaded.instances).toHaveLength(1);
      expect(loaded.instances[0].id).toBe(`p${pid}`);
      expect(loaded.instances[0].pid).toBe(pid);
    } finally {
      stopForce(pid);
      await waitForDead(pid);
    }
  }, 30000);
});

describe.serial("死 pid 清理", () => {
  test("加载时剔除死 pid 条目并原子回写", () => {
    saveRegistry({ version: 1, instances: [makeEntry()] });
    const loaded = loadRegistry();
    expect(loaded.instances).toHaveLength(0);
    const raw = JSON.parse(fs.readFileSync(path.join(tmp, "cli-instances.json"), "utf8"));
    expect(raw.instances).toHaveLength(0);
  });
});

describe.serial("withLock 并发竞速", () => {
  test("跨进程后进入者等待前者释放且都成功", async () => {
    const registryAbs = path.join(import.meta.dir, "..", "src", "registry.ts");
    const child = spawn(process.execPath, ["-e", `
      const { withLock } = await import(${JSON.stringify(registryAbs)});
      const t0 = Date.now();
      await new Promise((r) => setTimeout(r, 200));
      const r = withLock(() => "second");
      console.log(JSON.stringify({ r, ms: Date.now() - t0 }));
    `], {
      env: { ...process.env, GODOT_AUTOPILOT_CLI_HOME: tmp },
      stdio: ["ignore", "pipe", "pipe"],
    });
    const holdResult = withLock(() => {
      const start = Date.now();
      while (Date.now() - start < 800) {
        Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 50);
      }
      return "first";
    });
    const out = await new Promise<string>((resolve, reject) => {
      let buf = "";
      child.stdout.on("data", (d) => {
        buf += d.toString();
      });
      child.on("exit", (code) => {
        if (code === 0) resolve(buf);
        else reject(new Error(`子进程退出码 ${code}`));
      });
    });
    const result = JSON.parse(out.trim());
    expect(result.r).toBe("second");
    expect(result.ms).toBeGreaterThanOrEqual(400);
    expect(holdResult).toBe("first");
  });
});

describe.serial("孤儿 tmp 清理", () => {
  test("loadRegistry 删除死 pid 的孤儿 tmp 文件并保留当前进程 pid 的 tmp", () => {
    const orphan = path.join(tmp, "cli-instances.json.999999.tmp");
    const live = path.join(tmp, `cli-instances.json.${process.pid}.tmp`);
    fs.writeFileSync(orphan, "{}");
    fs.writeFileSync(live, "{}");
    loadRegistry();
    expect(fs.existsSync(orphan)).toBe(false);
    expect(fs.existsSync(live)).toBe(true);
  });
});

describe.serial("readRawEntries 绕锁修复", () => {
  test("子进程持锁期间 readRawEntries 等待锁释放后才返回", async () => {
    const registryAbs = path.join(import.meta.dir, "..", "src", "registry.ts");
    const rawAbs = path.join(import.meta.dir, "..", "src", "commands", "registry-raw.ts");
    const child = spawn(process.execPath, ["-e", `
      const { withLock } = await import(${JSON.stringify(registryAbs)});
      const { readRawEntries } = await import(${JSON.stringify(rawAbs)});
      const t0 = Date.now();
      withLock(() => {
        while (Date.now() - t0 < 600) {
          Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 50);
        }
        return "held";
      });
      const entries = readRawEntries();
      console.log(JSON.stringify({ count: entries.length, ms: Date.now() - t0 }));
    `], {
      env: { ...process.env, GODOT_AUTOPILOT_CLI_HOME: tmp },
      stdio: ["ignore", "pipe", "pipe"],
    });
    const out = await new Promise<string>((resolve, reject) => {
      let buf = "";
      child.stdout.on("data", (d) => {
        buf += d.toString();
      });
      child.on("exit", (code) => {
        if (code === 0) resolve(buf);
        else reject(new Error(`子进程退出码 ${code}`));
      });
    });
    const result = JSON.parse(out.trim());
    expect(result.count).toBe(0);
    expect(result.ms).toBeGreaterThanOrEqual(500);
  });
});

describe.serial("findById", () => {
  test("命中与未命中", async () => {
    const pid = spawnLongRunner();
    try {
      saveRegistry({ version: 1, instances: [makeEntry({ id: `p${pid}`, pid })] });
      expect(findById(`p${pid}`)?.pid).toBe(pid);
      expect(findById("pnope")).toBeUndefined();
    } finally {
      stopForce(pid);
      await waitForDead(pid);
    }
  }, 30000);
});

describe.serial("findLiveByProject", () => {
  test("归一化路径比较并复核存活", async () => {
    const pid = spawnLongRunner();
    try {
      const project = path.join(tmp, "MyProj");
      saveRegistry({ version: 1, instances: [makeEntry({ id: `p${pid}`, pid, project })] });
      const query = process.platform === "win32"
        ? project.toLowerCase().replace(/\\/g, "/")
        : project;
      expect(findLiveByProject(query)?.id).toBe(`p${pid}`);
      expect(findLiveByProject(path.join(tmp, "AbsentProj"))).toBeUndefined();
      saveRegistry({ version: 1, instances: [makeEntry({ id: "pdead", pid: 999999, project })] });
      expect(findLiveByProject(query)).toBeUndefined();
    } finally {
      stopForce(pid);
      await waitForDead(pid);
    }
  }, 30000);
});

describe.serial("锁偷取", () => {
  test("死 pid 且 mtime 过旧的锁文件被等待超时后偷取成功", async () => {
    const lock = path.join(tmp, "instances.lock");
    fs.writeFileSync(lock, String(999999));
    const stale = new Date(Date.now() - 60_000);
    fs.utimesSync(lock, stale, stale);
    const t0 = Date.now();
    expect(withLock(() => "stolen")).toBe("stolen");
    expect(Date.now() - t0).toBeGreaterThanOrEqual(1900);
  }, 15_000);

  test("存活 pid 的新鲜锁等待超时后抛 registry lock busy", async () => {
    const lock = path.join(tmp, "instances.lock");
    fs.writeFileSync(lock, String(process.pid));
    const t0 = Date.now();
    try {
      withLock(() => "never");
      expect.unreachable();
    } catch (e) {
      expect(e).toBeInstanceOf(CliError);
      expect((e as CliError).message).toBe("registry lock busy");
    }
    expect(Date.now() - t0).toBeGreaterThanOrEqual(1900);
    fs.rmSync(lock, { force: true });
  }, 15_000);
});
