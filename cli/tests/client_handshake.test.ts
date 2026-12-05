import { describe, expect, test } from "bun:test";
import fs from "node:fs";
import path from "node:path";

import { nativeToolInvoke } from "../src/discovery";
import { CliError, ExitCode } from "../src/errors";
import { buildAuthFrame } from "../src/ipc/client";
import { authOk, authReject, authToken, isAuthFrame, loadAuthFixture, startNativeServer } from "./support/native-ipc";

const RESULT_OK_FIXTURE = JSON.parse(
  fs.readFileSync(path.resolve(process.cwd(), "tests/contract/fixtures/result_ok.json"), "utf8"),
) as Record<string, unknown>;

function gcpResponse(message: Record<string, unknown>): Record<string, unknown> {
  const response: Record<string, unknown> = { ...RESULT_OK_FIXTURE };
  response.id = "r-" + String(message.id);
  response.request_id = message.id;
  response.method = message.method ?? "";
  response.params = [{ key: "result", value: JSON.stringify({ payload: { ok: true } }) }];
  return response;
}

async function catchError(p: Promise<unknown>): Promise<CliError> {
  try {
    await p;
  } catch (e) {
    expect(e).toBeInstanceOf(CliError);
    return e as CliError;
  }
  throw new Error("expected rejection but the promise resolved");
}

describe("nativeToolInvoke GCP 原生认证握手", () => {
  test("始终先发 auth 帧，auth_response 成功后才发 call.start", async () => {
    const kinds: string[] = [];
    const methods: string[] = [];
    const presented: unknown[] = [];
    const server = await startNativeServer((message, _socket, send) => {
      kinds.push(String(message.kind));
      methods.push(String(message.method));
      if (isAuthFrame(message)) {
        presented.push(authToken(message));
        authOk(message, send);
        return;
      }
      send(gcpResponse(message));
    });
    try {
      const outcome = await nativeToolInvoke(
        { kind: "tcp", host: "127.0.0.1", port: server.port, token: "test-token" },
        "", "system_status", {}, { timeoutMs: 1000 },
      );
      expect(outcome.ok).toBe(true);
      expect(kinds[0]).toBe("auth");
      expect(methods.includes("call.start")).toBe(true);
      expect(methods.includes("tools/call")).toBe(false);
      expect(presented).toEqual(["test-token"]);
    } finally {
      await server.close();
    }
  });

  test("正确 token 取自共享夹具并原样发送", () => {
    const request = loadAuthFixture("auth_request.json");
    expect(buildAuthFrame("test-token", String(request.id)) as unknown as Record<string, unknown>).toEqual(request);
    expect(loadAuthFixture("auth_response.json").status).toBe("ok");
  });

  test("错误 token 收到 auth_response error 后不调用工具", async () => {
    let calls = 0;
    const server = await startNativeServer((message, _socket, send) => {
      if (isAuthFrame(message)) {
        expect(authToken(message)).toBe("wrong-token");
        authReject(message, send);
        return;
      }
      calls += 1;
      send(gcpResponse(message));
    });
    try {
      const err = await catchError(nativeToolInvoke(
        { kind: "tcp", host: "127.0.0.1", port: server.port, token: "wrong-token" },
        "", "x", {}, { timeoutMs: 1000 },
      ));
      expect(err.code).toBe(ExitCode.Transport);
      expect(err.message).toContain("authentication failed");
      expect(err.message).toContain("code 7");
      expect(calls).toBe(0);
    } finally {
      await server.close();
    }
  });

  test("auth_response 超时报传输错误且不调用工具", async () => {
    let calls = 0;
    const server = await startNativeServer((message) => {
      if (isAuthFrame(message)) return;
      calls += 1;
    });
    try {
      const err = await catchError(nativeToolInvoke(
        { kind: "tcp", host: "127.0.0.1", port: server.port, token: "test-token" },
        "", "x", {}, { timeoutMs: 50 },
      ));
      expect(err.code).toBe(ExitCode.Transport);
      expect(err.message).toContain("authentication timed out");
      expect(calls).toBe(0);
    } finally {
      await server.close();
    }
  });

  test("IPC 不可达时报传输错误且不尝试任何其它通道", async () => {
    const probe = await startNativeServer(() => {});
    const port = probe.port;
    await probe.close();
    const err = await catchError(nativeToolInvoke(
      { kind: "tcp", host: "127.0.0.1", port, token: "token" }, "", "x", {}, { timeoutMs: 1000 },
    ));
    expect(err.code).toBe(ExitCode.Transport);
    expect(err.message).toContain("connection failed");
  });
});
