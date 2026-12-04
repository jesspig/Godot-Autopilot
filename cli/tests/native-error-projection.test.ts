import { describe, expect, test } from "bun:test";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

import { nativeToolInvoke, type NativeCallOutcome } from "../src/discovery";
import { authOk, isAuthFrame, startNativeServer, type NativeSend } from "./support/native-ipc";

const ROOT = path.resolve(fileURLToPath(new URL("../..", import.meta.url)));
const CLI_SCRIPT = path.join(ROOT, "cli", "bin", "gda.ts");
const BUN = Bun.which("bun") ?? process.execPath;
const TMP_ROOT = fs.mkdtempSync(path.join(os.tmpdir(), "gda-q26-projection-"));
process.env.GODOT_AUTOPILOT_HOME = TMP_ROOT;
process.env.GODOT_AUTOPILOT_CLI_HOME = path.join(TMP_ROOT, "cli");

const NATIVE_ERROR_MESSAGE = JSON.stringify({
  code: "missing_parameter",
  error: "missing required parameter: name",
  retryable: false,
});

function gcpResult(message: { id?: unknown; method?: unknown }, status: string, record: Record<string, unknown>): Record<string, unknown> {
  return {
    v: 1,
    kind: "response",
    id: "r-" + String(message.id),
    request_id: message.id,
    method: String(message.method ?? ""),
    status,
    error: 0,
    error_message: "",
    params: [{ key: "result", value: JSON.stringify(record) }],
  };
}

async function withServer(
  record: Record<string, unknown>,
  run: (port: number, instanceId: string) => Promise<void>,
): Promise<void> {
  const server = await startNativeServer((message, _socket, send: NativeSend) => {
    if (isAuthFrame(message)) {
      authOk(message, send);
      return;
    }
    if (message.method === "call.start") {
      send(gcpResult(message, "pending", { task_id: "task-3", request_id: String(message.id) }));
      return;
    }
    if (message.method === "call.get" || message.method === "task.get") {
      send(gcpResult(message, "ok", record));
      return;
    }
    send(gcpResult(message, "ok", {}));
  });
  try {
    const instanceId = "gda-test-native-" + String(server.port);
    await run(server.port, instanceId);
  } finally {
    await server.close();
  }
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

describe("Q26 native task 错误投影", () => {
  test("失败 task record 投影为 ok=false 且携带 error_symbol/error_message", async () => {
    await withServer({
      task_id: "task-3",
      state: "failed",
      result: "",
      error_symbol: "missing_parameter",
      error_message: NATIVE_ERROR_MESSAGE,
    }, async (port) => {
      const outcome: NativeCallOutcome = await nativeToolInvoke(
        { kind: "tcp", host: "127.0.0.1", port, token: "test-token" },
        "", "get_project_settings", {}, { timeoutMs: 2000 },
      );
      expect(outcome.ok).toBe(false);
      expect(outcome.error_symbol).toBe("missing_parameter");
      expect(outcome.error_message).toBe(NATIVE_ERROR_MESSAGE);
      expect(outcome.payload).toBe("");
    });
  });

  test("成功 task record 仍投影为 ok=true 且 result 不变", async () => {
    await withServer({
      task_id: "task-6",
      state: "succeeded",
      result: JSON.stringify({ result: 1152 }),
      error_symbol: "none",
      error_message: "",
    }, async (port) => {
      const outcome: NativeCallOutcome = await nativeToolInvoke(
        { kind: "tcp", host: "127.0.0.1", port, token: "test-token" },
        "", "get_project_settings", {}, { timeoutMs: 2000 },
      );
      expect(outcome.ok).toBe(true);
      expect(outcome.payload).toBe(JSON.stringify({ result: 1152 }));
      expect(outcome.error_symbol).toBeUndefined();
    });
  });

  test("CLI call 信封对缺 name 的 native 失败输出 ok=false + missing_parameter", async () => {
    await withServer({
      task_id: "task-3",
      state: "failed",
      result: "",
      error_symbol: "missing_parameter",
      error_message: NATIVE_ERROR_MESSAGE,
    }, async (_port, instanceId) => {
      const proc = Bun.spawn([BUN, CLI_SCRIPT, "--id", instanceId, "call", "get_project_settings", "--args", "{}", "--json"], {
        cwd: ROOT,
        env: childEnv(),
        stdin: "ignore",
        stdout: "pipe",
        stderr: "pipe",
      });
      const timer = setTimeout(() => proc.kill(), 10_000);
      const [stdout, stderr, status] = (await Promise.all([
        new Response(proc.stdout).text(),
        new Response(proc.stderr).text(),
        proc.exited,
      ])) as [string, string, number];
      clearTimeout(timer);
      const envelope = JSON.parse(stdout.trim()) as {
        ok: boolean;
        command: string;
        data: unknown;
        error: { code: string; message: string } | null;
      };
      expect(envelope.command).toBe("tool.call");
      expect(envelope.ok).toBe(false);
      expect(envelope.data).toBeNull();
      expect(envelope.error?.code).toBe("missing_parameter");
      expect(envelope.error?.message).toBe("missing required parameter: name");
      expect(status).not.toBe(0);
      expect(stderr).toContain("missing required parameter: name");
    });
  });
});
