import { describe, expect, test } from "bun:test";

import {
  deepScalar,
  deepField,
  failText,
  isProcessAlive,
  parseJson,
  reviveJson,
  toolPayload,
  transportFailure,
} from "./smoke";

describe("engine smoke payload parsing", () => {
  test("parseJson tolerates undefined and empty output", () => {
    expect(parseJson(undefined)).toBeNull();
    expect(parseJson("")).toBeNull();
    expect(parseJson("not json")).toBeNull();
    expect(parseJson('{"ok":true}')).toEqual({ ok: true });
  });

  test("reviveJson parses JSON embedded in string fields", () => {
    const revived = reviveJson({ ok: true, data: '{"result":{"error":"no_probe"}}' }) as Record<string, unknown>;
    expect(revived.data).toEqual({ result: { error: "no_probe" } });
  });

  test("toolPayload unwraps nested execute_script result strings", () => {
    const probe = toolPayload({ ok: true, data: '{"result":{"marker":"gda-engine-smoke-v1","frames_seen":7}}' });
    expect(deepField(probe, "marker")).toBe("gda-engine-smoke-v1");
    expect(Number(deepField(probe, "frames_seen"))).toBe(7);
    const frames = toolPayload({ ok: true, data: { result: 587, execution_time_ms: 3 } });
    expect(deepScalar(frames, ["return_value", "result"])).toBe(587);
  });

  test("failText classifies timeout separately from a normal exit", () => {
    const timedOut = failText({
      args: [], code: null, signal: null, stdout: "", stderr: "",
      error: "spawnSync dist/gda ETIMEDOUT", timedOut: true, durationMs: 120000,
    });
    expect(timedOut).toContain("exit=null");
    expect(timedOut).toContain("timeout_after=120000ms");
    expect(timedOut).not.toContain("signal=");
    const exited = failText({
      args: [], code: 2, signal: null, stdout: "", stderr: "boom",
      error: "", timedOut: false, durationMs: 40,
    });
    expect(exited).toBe("exit=2 | boom");
  });

  test("transportFailure retries only transport-shaped failures", () => {
    const base = { args: [] as string[], signal: null, stdout: "", stderr: "", error: "", durationMs: 0 };
    expect(transportFailure({ ...base, code: 2, stdout: '{"ok":false,"error":{"code":"TRANSPORT_FAILURE","message":"no native IPC endpoint is available"}}', timedOut: false })).toBe(true);
    expect(transportFailure({ ...base, code: 1, stdout: '{"ok":false,"error":{"code":"TOOL_FAILURE","message":"tool rejected"}}', timedOut: false })).toBe(false);
    expect(transportFailure({ ...base, code: 0, stdout: '{"ok":true}', timedOut: false })).toBe(false);
    expect(transportFailure({ ...base, code: null, timedOut: true })).toBe(true);
  });

  test("isProcessAlive recognizes the current process only", () => {
    expect(isProcessAlive(process.pid)).toBe(true);
    expect(isProcessAlive(0)).toBe(false);
    expect(isProcessAlive(2147483646)).toBe(false);
  });
});
