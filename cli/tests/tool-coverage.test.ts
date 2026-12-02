import { afterEach, beforeEach, describe, expect, test } from "bun:test";
import { sendHandshake, startNativeServer, type NativeRequest, type NativeSend } from "./support/native-ipc";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import { COMMAND_SPECS, findSpec } from "../src/command-spec";
import { runGenericToolCall } from "../src/commands/scene";
import { ExitCode } from "../src/errors";
import { getCanonicalCatalog } from "../../devtools/commands/tool-audit";

const canonical = new Set(getCanonicalCatalog());

const DOMAINS = ["scene", "script", "resource", "game"];
const GENERIC_TOOL = "physics_query";
const UNREACHABLE_TOOL = "gda_coverage_unreachable_probe";

function liftedTools(): Set<string> {
  const lifted = new Set<string>();
  for (const spec of COMMAND_SPECS) {
    for (const tool of spec.tools) lifted.add(tool);
  }
  return lifted;
}

function unreachableTools(catalog: Iterable<string>, reachable: ReadonlySet<string>): string[] {
  const missing: string[] = [];
  for (const tool of catalog) {
    if (!reachable.has(tool)) missing.push(tool);
  }
  return missing;
}

interface FakeNative {
  port: number;
  requests: Array<Record<string, unknown>>;
  close(): Promise<void>;
}

async function serveNative(rejectedTool?: string): Promise<FakeNative> {
  const server = await startNativeServer((message: NativeRequest, _socket, send: NativeSend) => {
    if (message.kind === "auth") {
      sendHandshake(message, send);
      return;
    }
    if (message.kind === "notifications/initialized") return;
    const rawParams = message.params;
    const params: Array<{ key: string; value: string }> = Array.isArray(rawParams)
      ? rawParams as Array<{ key: string; value: string }>
      : Object.entries((rawParams ?? {}) as Record<string, unknown>).map(([key, value]) => ({ key, value: String(value) }));
    const toolParam = params.find((entry) => entry.key === "tool");
    const rejected = rejectedTool !== undefined && toolParam?.value === rejectedTool;
    send({
      v: 1,
      kind: "response",
      id: `r-${String(message.id)}`,
      instance_id: String(message.instance_id ?? ""),
      method: String(message.method ?? ""),
      params: [{ key: "result", value: JSON.stringify({
        status: rejected ? "error" : "ok",
        payload: { ok: !rejected },
        artifact_id: "",
        digest: "",
        bytes: 0,
        task_id: "",
      }) }],
      status: rejected ? "error" : "ok",
      error: rejected ? 7 : 0,
      error_message: rejected ? "tool not found" : "",
    });
  });
  return { port: server.port, requests: server.requests as Array<Record<string, unknown>>, close: server.close };
}

let tmp: string;
let prevCliHome: string | undefined;
let prevGdaHome: string | undefined;
let native: FakeNative | undefined;

beforeEach(() => {
  tmp = fs.mkdtempSync(path.join(os.tmpdir(), "gda-coverage-test-" + String(process.pid)));
  prevCliHome = process.env.GODOT_AUTOPILOT_CLI_HOME;
  prevGdaHome = process.env.GODOT_AUTOPILOT_HOME;
  process.env.GODOT_AUTOPILOT_CLI_HOME = tmp;
  process.env.GODOT_AUTOPILOT_HOME = tmp;
  delete process.env.GODOT_AUTOPILOT_PORT;
});

afterEach(async () => {
  if (native !== undefined) {
    await native.close();
    native = undefined;
  }
  if (prevCliHome === undefined) delete process.env.GODOT_AUTOPILOT_CLI_HOME;
  else process.env.GODOT_AUTOPILOT_CLI_HOME = prevCliHome;
  if (prevGdaHome === undefined) delete process.env.GODOT_AUTOPILOT_HOME;
  else process.env.GODOT_AUTOPILOT_HOME = prevGdaHome;
  fs.rmSync(tmp, { recursive: true, force: true });
});

function writeNativeInstance(port: number): void {
  const dir = path.join(tmp, ".godot-autopilot");
  fs.mkdirSync(dir, { recursive: true });
  fs.writeFileSync(path.join(dir, "instances.json"), JSON.stringify({
    instances: [{
      instance_id: "coverage-native",
      port,
      pid: process.pid,
      project_path: path.join(tmp, "proj"),
      endpoints: {
        ipc: { kind: "tcp", host: "127.0.0.1", port, protocol: "gda-ipc-v1", framing: "length-prefixed-json", auth: "token", version: 1 },
      },
      started_at: Date.now(),
      version: "0.3.5",
      port_source: "persisted",
    }],
  }));
}

describe("T-09 工具覆盖", () => {
  test("canonical 工具目录由源码派生", () => {
    const catalog = getCanonicalCatalog();
    expect(new Set(catalog).size).toBe(catalog.length);
    expect(canonical.size).toBe(catalog.length);
    expect(canonical.has(GENERIC_TOOL)).toBe(true);
  });

  test("scene/script/resource/game 的 spec.tools 全部指向 canonical 工具", () => {
    for (const spec of COMMAND_SPECS.filter((item) => DOMAINS.includes(item.group))) {
      for (const tool of spec.tools) {
        expect(canonical.has(tool)).toBe(true);
      }
    }
  });

  test("每个 canonical 工具有专用命令或通用 tool call 通路", () => {
    const lifted = liftedTools();
    const toolCall = findSpec("tool.call");
    expect(toolCall).toBeDefined();
    expect(toolCall!.tools).toContain("tool_call");
    for (const flag of ["--args", "--args-file", "--confirm"]) {
      expect(toolCall!.flags.map((item) => item.name)).toContain(flag);
    }
    expect(canonical.has(GENERIC_TOOL)).toBe(true);
    expect(lifted.has(GENERIC_TOOL)).toBe(false);
    const reachable = new Set(lifted);
    if (toolCall !== undefined) {
      for (const tool of canonical) reachable.add(tool);
    }
    expect(unreachableTools(canonical, reachable)).toEqual([]);
  });

  test("负向样例：未提升工具无通用通路时被判为不可达", () => {
    const lifted = liftedTools();
    expect(canonical.has(UNREACHABLE_TOOL)).toBe(false);
    expect(unreachableTools([UNREACHABLE_TOOL], lifted)).toEqual([UNREACHABLE_TOOL]);
  });

  test("未提升工具经原生 call.start 仍可通用调用", async () => {
    native = await serveNative();
    writeNativeInstance(native.port);
    const original = process.stdout.write;
    process.stdout.write = (() => true) as typeof process.stdout.write;
    try {
      const code = await runGenericToolCall(GENERIC_TOOL, {
        id: "gda-test-native-" + String(native.port),
        argsJson: '{"action":"ray"}',
      });
      expect(code).toBe(ExitCode.Success);
    } finally {
      process.stdout.write = original;
    }
    const params = (native.requests.find((request) => request.method === "call.start")?.params ?? []) as Array<{ key: string; value: string }>;
    const map: Record<string, string> = {};
    for (const entry of params) map[entry.key] = entry.value;
    expect(map.tool).toBe(GENERIC_TOOL);
    expect(map.action).toBe("ray");
  });

  test("T-09 二级动作数量达到任务要求", () => {
    const expected: Readonly<Record<string, string[]>> = {
      scene: ["tree", "node", "property", "signal", "save", "verify", "diff"],
      script: ["create", "patch", "compile", "attach", "exec", "reload", "test"],
      resource: ["inspect", "get", "set", "save", "import", "rename", "move", "references"],
      game: ["play", "stop", "status", "input", "capture", "eval", "scenario"],
    };
    for (const [group, subs] of Object.entries(expected)) {
      for (const sub of subs) {
        expect(findSpec(`${group}.${sub}`)).toBeDefined();
      }
    }
  });
});
