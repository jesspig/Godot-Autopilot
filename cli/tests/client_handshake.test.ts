import { describe, expect, test } from "bun:test";

import { callTool, getHandshakeInfo } from "../src/rpc/client";
import { CliError, ExitCode } from "../src/errors";
import { buildAuthFrame } from "../src/ipc/client";
import { authOk, authReject, authToken, isAuthFrame, loadAuthFixture, rpcResult, startNativeServer } from "./support/native-ipc";

async function catchError(p: Promise<unknown>): Promise<CliError> {
  try {
    await p;
  } catch (e) {
    expect(e).toBeInstanceOf(CliError);
    return e as CliError;
  }
  throw new Error("expected rejection but the promise resolved");
}

describe("callTool GCP 原生认证握手", () => {
  test("始终先发 auth 帧，auth_response 成功后才发 tools/call", async () => {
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
      send(rpcResult(message.id, { content: [{ type: "text", text: "{}" }] }));
    });
    try {
      const res = await callTool("system_status", {}, {
        port: server.port,
        ipcEndpoint: { kind: "tcp", host: "127.0.0.1", port: server.port, token: "fixture-token" },
      });
      expect(res.result).toEqual({ content: [{ type: "text", text: "{}" }] });
      expect(kinds[0]).toBe("auth");
      expect(methods.includes("initialize")).toBe(false);
      expect(methods.includes("tools/call")).toBe(true);
      expect(presented).toEqual(["fixture-token"]);
      expect(getHandshakeInfo(server.port)?.protocol_version).toBe("gcp-native");
    } finally {
      await server.close();
    }
  });

  test("正确 token 取自共享夹具并原样发送", () => {
    const request = loadAuthFixture("auth_request.json");
    const built = buildAuthFrame("test-token", String(request.id));
    expect(built).toEqual(request);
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
      send(rpcResult(message.id, { content: [] }));
    });
    try {
      const err = await catchError(callTool("x", {}, {
        port: server.port,
        ipcEndpoint: { kind: "tcp", host: "127.0.0.1", port: server.port, token: "wrong-token" },
      }));
      expect(err.code).toBe(ExitCode.Transport);
      expect(err.message).toContain("IPC authentication failed");
      expect(err.message).toContain("code 7");
      expect(calls).toBe(0);
    } finally {
      await server.close();
    }
  });

  test("auth_response 超时报传输错误且不调用工具", async () => {
    let calls = 0;
    const server = await startNativeServer((message, _socket, _send) => {
      if (isAuthFrame(message)) return;
      calls += 1;
    });
    try {
      const err = await catchError(callTool("x", {}, {
        port: server.port,
        timeoutSec: 0.05,
        ipcEndpoint: { kind: "tcp", host: "127.0.0.1", port: server.port, token: "test-token" },
      }));
      expect(err.code).toBe(ExitCode.Transport);
      expect(err.message).toContain("authentication timed out");
      expect(calls).toBe(0);
    } finally {
      await server.close();
    }
  });

  test("未发 auth 帧直接 tools/call 不会被 CLI 产生", async () => {
    const first: string[] = [];
    const server = await startNativeServer((message, _socket, send) => {
      first.push(String(message.kind ?? message.method));
      if (isAuthFrame(message)) {
        authOk(message, send);
        return;
      }
      send(rpcResult(message.id, { content: [] }));
    });
    try {
      await callTool("x", {}, {
        port: server.port,
        ipcEndpoint: { kind: "tcp", host: "127.0.0.1", port: server.port, token: "test-token" },
      });
      expect(first[0]).toBe("auth");
      expect(first.includes("tools/call")).toBe(true);
    } finally {
      await server.close();
    }
  });

  test("IPC 不可达时报传输错误且不尝试任何其它通道", async () => {
    const probe = await startNativeServer(() => {});
    const port = probe.port;
    await probe.close();
    const err = await catchError(callTool("x", {}, { port }));
    expect(err.code).toBe(ExitCode.Transport);
    expect(err.message).toContain("refused the connection");
  });
});
