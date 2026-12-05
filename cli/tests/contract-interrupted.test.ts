import { afterAll, describe, expect, test } from "bun:test";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

import { flagMigrationMessage } from "../src/args";
import { parseGlobalOptions } from "../src/command-spec";
import {
  sideEffectRisk,
  setToolSideEffects,
  toolRisk,
} from "../src/command-spec";
import { CliError, ExitCode } from "../src/errors";
import {
  failureEnvelope,
  outputFormat,
  writeFailure,
} from "../src/output";

const ROOT = path.resolve(fileURLToPath(new URL("../..", import.meta.url)));
const CLI_SCRIPT = path.join(ROOT, "cli", "bin", "gda.ts");
const BUN = Bun.which("bun") ?? process.execPath;
const CONTRACT_HOME = path.join(ROOT, "cli", "tests", ".tmp-contract-contract");

afterAll(() => {
  fs.rmSync(CONTRACT_HOME, { recursive: true, force: true });
});

interface RunResult {
  status: number;
  stdout: string;
  stderr: string;
}

async function runCli(args: string[]): Promise<RunResult> {
  const env: Record<string, string> = {};
  for (const [key, value] of Object.entries(process.env)) {
    if (value !== undefined) env[key] = value;
  }
  delete env.GODOT_AUTOPILOT_PORT;
  env.GODOT_AUTOPILOT_HOME = CONTRACT_HOME;
  const proc = Bun.spawn([BUN, CLI_SCRIPT, ...args], {
    cwd: ROOT,
    env,
    stdin: "ignore",
    stdout: "pipe",
    stderr: "pipe",
  });
  const [stdout, stderr, status] = (await Promise.all([
    new Response(proc.stdout).text(),
    new Response(proc.stderr).text(),
    proc.exited,
  ])) as [string, string, number];
  return { status, stdout, stderr };
}

function parseEnvelope(text: string): Record<string, unknown> {
  const trimmed = text.trim();
  expect(() => JSON.parse(trimmed)).not.toThrow();
  return JSON.parse(trimmed) as Record<string, unknown>;
}

describe("中断契约一致性：flag 迁移", () => {
  test("parseArgv 对旧 flag 给出改名提示而不是裸 unknown option", () => {
    const force = flagMigrationMessage("--force");
    expect(force).toContain("renamed");
    expect(force).toContain("--force-stop");
    expect(force).toContain("--force-clear");
    const all = flagMigrationMessage("--all");
    expect(all).toContain("renamed");
    expect(all).toContain("--all-projects");
    expect(flagMigrationMessage("--pretty")).toBeUndefined();
    try {
      parseGlobalOptions(["stop", "--force"]);
      throw new Error("expected usage error");
    } catch (error) {
      expect(error).toBeInstanceOf(CliError);
      expect((error as CliError).code).toBe(ExitCode.Usage);
      expect((error as CliError).message).toContain("has been renamed");
    }
  });
});

describe("中断契约一致性：风险判定", () => {
  test("真实工具名得到高风险，服务端 side_effect 可覆盖", () => {
    expect(toolRisk("code_execute")).toBe("high");
    expect(toolRisk("editor_scene_control")).toBe("high");
    expect(toolRisk("delete_scene_node")).toBe("high");
    expect(toolRisk("os_process")).toBe("high");
    expect(toolRisk("ping")).toBe("none");
    expect(sideEffectRisk("destructive")).toBe("high");
    expect(sideEffectRisk("writes_file")).toBe("low");
    expect(sideEffectRisk("none")).toBe("none");
    expect(sideEffectRisk(undefined)).toBe("high");
    try {
      setToolSideEffects(new Map([["code_execute", "none"]]));
      expect(toolRisk("code_execute")).toBe("none");
      setToolSideEffects(new Map([["mystery_tool", "destructive"]]));
      expect(toolRisk("mystery_tool")).toBe("high");
    } finally {
      setToolSideEffects(null);
    }
  });

  test("未知 GDA 命名空间工具 fail-closed", () => {
    expect(toolRisk("os_never_seen_before")).toBe("high");
    expect(toolRisk("scene_new_unknown_action")).toBe("high");
  });
});

describe("中断契约一致性：失败渲染兜底", () => {
  test("outputFormat 拒绝 yaml，失败路径仍输出合法 JSON 信封", () => {
    expect(() => outputFormat({ formatText: "yaml" })).toThrow(/--format must be json/);
    let stderr = "";
    const original = process.stderr.write;
    process.stderr.write = ((chunk: string | Uint8Array) => {
      stderr += String(chunk);
      return true;
    }) as typeof process.stderr.write;
    let stdout = "";
    const originalOut = process.stdout.write;
    process.stdout.write = ((chunk: string | Uint8Array) => {
      stdout += String(chunk);
      return true;
    }) as typeof process.stdout.write;
    let code = -1;
    try {
      code = writeFailure("editor.ping", new CliError(ExitCode.Usage, "bad format"), {
        formatText: "yaml",
      });
    } finally {
      process.stderr.write = original;
      process.stdout.write = originalOut;
    }
    expect(code).toBe(ExitCode.Usage);
    expect(stderr).toContain("bad format");
    const envelope = parseEnvelope(stdout);
    expect(envelope.ok).toBe(false);
    expect((envelope.error as { code: string }).code).toBe("USAGE_ERROR");
    expect(failureEnvelope("x", new Error("boom")).error?.message).toBe("boom");
  });
});

describe("中断契约一致性：进程级退出码与文案", () => {
  test("gda stop --force 退出 3，提示已改名", async () => {
    const result = await runCli(["stop", "--force"]);
    expect(result.status).toBe(ExitCode.Usage);
    expect(result.stderr).toContain("--force has been renamed");
    expect(result.stderr).toContain("--force-stop");
    expect(result.stderr).toContain("--force-clear");
    const envelope = parseEnvelope(result.stdout);
    expect(envelope.ok).toBe(false);
    expect((envelope.error as { code: string }).code).toBe("USAGE_ERROR");
    expect(result.stderr).not.toContain("at outputFormat");
  });

  test("gda ping --format yaml 退出 3，stdout 仍是合法 JSON 信封", async () => {
    const result = await runCli(["ping", "--format", "yaml"]);
    expect(result.status).toBe(ExitCode.Usage);
    expect(result.stderr).toContain("--format must be json");
    const envelope = parseEnvelope(result.stdout);
    expect(envelope.ok).toBe(false);
    expect((envelope.error as { code: string }).code).toBe("USAGE_ERROR");
    expect(result.stderr).not.toContain("at outputFormat");
  });

  test("gda call code_execute 退出 4，不发送请求且摘要风险 high", async () => {
    const { registerNativeServer } = await import("./support/native-ipc");
    const savedHome = process.env.GODOT_AUTOPILOT_HOME;
    process.env.GODOT_AUTOPILOT_HOME = CONTRACT_HOME;
    registerNativeServer(1);
    const result = await runCli(["call", "code_execute"]);
    if (savedHome === undefined) delete process.env.GODOT_AUTOPILOT_HOME; else process.env.GODOT_AUTOPILOT_HOME = savedHome;
    expect(result.status).toBe(ExitCode.ConfirmationRequired);
    const envelope = parseEnvelope(result.stdout);
    expect(envelope.ok).toBe(false);
    expect((envelope.error as { code: string }).code).toBe("CONFIRMATION_REQUIRED");
    expect((envelope.error as { request_sent: boolean }).request_sent).toBe(false);
    const confirmation = (envelope.error as { confirmation?: Record<string, unknown> }).confirmation;
    expect(confirmation?.tool).toBe("code_execute");
    expect(confirmation?.risk).toBe("high");
    expect(result.stderr).not.toContain("cannot reach the native control plane");
  });
});
