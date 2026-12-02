import { describe, expect, test } from "bun:test";

import { nativeToolInvoke } from "../src/discovery";
import { CliError, ExitCode, isIpcAuthRejected, isIpcRequestSent, markIpcAuthRejected, markIpcRequestSent } from "../src/errors";
import { authOk, sendHandshake, startNativeServer } from "./support/native-ipc";

describe("IPC 失败分类标记", () => {
  test("请求已发送与认证拒绝标记互不混淆", () => {
    const plain = new CliError(ExitCode.Transport, "connection refused");
    expect(isIpcRequestSent(plain)).toBe(false);
    expect(isIpcAuthRejected(plain)).toBe(false);

    const sent = markIpcRequestSent(new CliError(ExitCode.Transport, "closed"));
    expect(isIpcRequestSent(sent)).toBe(true);
    expect(isIpcAuthRejected(sent)).toBe(false);

    const auth = markIpcAuthRejected(new CliError(ExitCode.Transport, "token rejected"));
    expect(isIpcAuthRejected(auth)).toBe(true);
    expect(isIpcRequestSent(auth)).toBe(false);
  });
});

describe("IPC 发送后失败禁止重发", () => {
  test("call.start 已收到后连接断开，不重发也不改投其它实例", async () => {
    let seenCall = false;
    const ipc = await startNativeServer((message, socket, send) => {
      if (message.kind === "auth") {
        sendHandshake(message, send);
        return;
      }
      if (message.method === "call.start") {
        if (seenCall) throw new Error("call.start was retried");
        seenCall = true;
        socket.destroy();
      }
    });
    let alternateHits = 0;
    const alternate = await startNativeServer((message, _socket, send) => {
      if (message.kind === "auth") {
        authOk(message, send);
        return;
      }
      alternateHits += 1;
      send({
        v: 1,
        kind: "response",
        id: "r-" + String(message.id),
        request_id: message.id,
        status: "ok",
        error: 0,
        error_message: "",
        params: [],
      });
    });
    try {
      let caught: unknown;
      try {
        await nativeToolInvoke(
          { kind: "tcp", host: "127.0.0.1", port: ipc.port, token: "test-token" },
          "", "mutating_tool", {}, { timeoutMs: 2000 },
        );
      } catch (error) {
        caught = error;
      }
      expect(seenCall).toBe(true);
      expect(alternateHits).toBe(0);
      expect(caught).toBeInstanceOf(CliError);
      expect((caught as CliError).code).toBe(ExitCode.Transport);
      expect(isIpcRequestSent(caught)).toBe(true);
    } finally {
      await ipc.close();
      await alternate.close();
    }
  });
});
