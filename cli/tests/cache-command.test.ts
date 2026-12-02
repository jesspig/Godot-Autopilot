import { afterEach, beforeEach, describe, expect, test } from "bun:test";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import type { GlobalOptions } from "../src/args";
import { writeManifest, type CacheManifest } from "../src/cache";
import { run as runCache } from "../src/commands/cache";
import { CliError, ExitCode } from "../src/errors";
import { setActiveCommand } from "../src/output";

let tmp: string;
let previousHome: string | undefined;
const opts = { formatText: "json", pretty: false } as GlobalOptions;

function manifest(version: string): CacheManifest {
  return {
    artifact: "plugin",
    version,
    source: "github",
    asset: "addons.zip",
    sha256: "a".repeat(64),
    size: 10,
    platform: "any",
    lang: "any",
    fetched_at: "2026-12-02T00:00:00Z",
    builtin: false,
  };
}

async function capture(fn: () => Promise<number>): Promise<{ code: number; stdout: string }> {
  const chunks: string[] = [];
  const original = process.stdout.write;
  process.stdout.write = ((chunk: string | Uint8Array) => {
    chunks.push(String(chunk));
    return true;
  }) as typeof process.stdout.write;
  try {
    const code = await fn();
    return { code, stdout: chunks.join("") };
  } finally {
    process.stdout.write = original;
  }
}

beforeEach(() => {
  tmp = fs.mkdtempSync(path.join(os.tmpdir(), "gda-cache-command-"));
  previousHome = process.env.GODOT_AUTOPILOT_HOME;
  process.env.GODOT_AUTOPILOT_HOME = tmp;
});

afterEach(() => {
  if (previousHome === undefined) delete process.env.GODOT_AUTOPILOT_HOME;
  else process.env.GODOT_AUTOPILOT_HOME = previousHome;
  fs.rmSync(tmp, { recursive: true, force: true });
});

describe("cache 命令", () => {
  test("默认 list 返回同形 envelope 与 manifest 列表", async () => {
    writeManifest(manifest("0.3.1"));
    setActiveCommand("cache.list");
    const { code, stdout } = await capture(() => runCache([], opts));
    expect(code).toBe(ExitCode.Success);
    const envelope = JSON.parse(stdout.trim());
    expect(envelope.ok).toBe(true);
    expect(envelope.command).toBe("cache.list");
    expect(envelope.data.manifests).toHaveLength(1);
    expect(envelope.data.manifests[0].version).toBe("0.3.1");
  });

  test("info 返回 cache 根目录与统计", async () => {
    writeManifest(manifest("0.3.2"));
    setActiveCommand("cache.info");
    const { code, stdout } = await capture(() => runCache(["info"], opts));
    expect(code).toBe(ExitCode.Success);
    const envelope = JSON.parse(stdout.trim());
    expect(envelope.command).toBe("cache.info");
    expect(envelope.data.manifests).toBe(1);
    expect(envelope.data.root).toContain(tmp);
  });

  test("list 按 --artifact 过滤", async () => {
    writeManifest(manifest("0.3.1"));
    writeManifest({ ...manifest("0.3.2"), artifact: "skills" });
    const { stdout } = await capture(() => runCache(["list"], { ...opts, artifactText: "skills" } as GlobalOptions));
    const envelope = JSON.parse(stdout.trim());
    expect(envelope.data.manifests).toHaveLength(1);
    expect(envelope.data.manifests[0].artifact).toBe("skills");
  });

  test("未知子命令与多余参数报用法错误", async () => {
    await expect(runCache(["bogus"], opts)).rejects.toThrow(/unknown cache subcommand/);
    await expect(runCache(["list", "info"], opts)).rejects.toThrow(/at most one subcommand/);
    await expect(runCache(["list"], { ...opts, artifactText: "bad" } as GlobalOptions)).rejects.toThrow(CliError);
  });

  test("clear 缺少 --force-clear 时拒绝执行", async () => {
    writeManifest(manifest("0.3.1"));
    await expect(runCache(["clear"], opts)).rejects.toThrow(/--force-clear/);
    const { code } = await capture(() => runCache(["clear"], { ...opts, force: true } as GlobalOptions));
    expect(code).toBe(ExitCode.Success);
  });
});
