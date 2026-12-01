import { describe, expect, test } from "bun:test";

import { stopMethod } from "../src/commands/stop";
import { isValidProbePid, parseProcessStartTimeOutput, processStartTime, stopIdentityDecision } from "../src/process";

describe("停止方法选择", () => {
  test("显式强制时强制", () => {
    expect(stopMethod(true, false)).toBe("force");
    expect(stopMethod(true, true)).toBe("force");
  });

  test("无窗口实例强制，因为没有窗口可响应优雅关闭请求", () => {
    expect(stopMethod(undefined, true)).toBe("force");
    expect(stopMethod(false, true)).toBe("force");
  });

  test("有窗口且未强制时优雅关闭", () => {
    expect(stopMethod(undefined, false)).toBe("graceful");
    expect(stopMethod(false, false)).toBe("graceful");
  });
});

describe("停止身份证据门禁", () => {
  test("同源登记与观测时间一致时允许停止", () => {
    const text = "2026-12-01T00:00:00.379Z";
    const observed = parseProcessStartTimeOutput(text);
    expect(observed).toBe(Date.parse(text));
    expect(stopIdentityDecision(text, observed, false, false)).toBe(true);
  });

  test("登记时间陈旧或不可解析时拒绝，端点存活或 force-any 才放行", () => {
    const observed = Date.parse("2026-12-01T00:00:00.379Z");
    expect(stopIdentityDecision("2020-01-01T00:00:00.000Z", observed, false, false)).toBe(false);
    expect(stopIdentityDecision("not-a-time", null, false, false)).toBe(false);
    expect(stopIdentityDecision("not-a-time", null, true, false)).toBe(true);
    expect(stopIdentityDecision("2020-01-01T00:00:00.000Z", observed, true, false)).toBe(false);
    expect(stopIdentityDecision("not-a-time", null, false, true)).toBe(true);
  });

  test("仅读到创建时间不构成证据", () => {
    const observed = Date.parse("2026-12-01T00:00:00.379Z");
    expect(stopIdentityDecision(undefined, observed, false, false)).toBe(false);
  });
});

describe("进程创建时间读取", () => {
  test("Windows 时间字符串解析为有限毫秒值", () => {
    const parsed = parseProcessStartTimeOutput("2026-12-01T08:00:00.3790000+08:00\r\n");
    expect(parsed).not.toBeNull();
    expect(Number.isFinite(parsed)).toBe(true);
    expect(parsed).toBe(Date.parse("2026-12-01T00:00:00.379Z"));
    expect(parseProcessStartTimeOutput("not-a-time")).toBeNull();
  });

  test("非数字或非安全整数 pid 不进入探测命令", () => {
    expect(isValidProbePid(Number.NaN)).toBe(false);
    expect(isValidProbePid(0)).toBe(false);
    expect(isValidProbePid(1.5)).toBe(false);
    expect(isValidProbePid(Number.MAX_SAFE_INTEGER + 1)).toBe(false);
    expect(processStartTime(Number.NaN)).toBeNull();
    expect(processStartTime(0)).toBeNull();
    expect(processStartTime(1.5)).toBeNull();
  });
});
