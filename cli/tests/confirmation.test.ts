import { describe, expect, test } from "bun:test";
import fs from "node:fs";
import path from "node:path";

import { encodeCallParams } from "../src/discovery";
import { ExitCode } from "../src/errors";
import {
  confirmationText,
  isConfirmed,
  requireConfirmation,
  type ConfirmationSummary,
} from "../src/output";

function summary(): ConfirmationSummary {
  return {
    command: "scene.node.add",
    tool: "create_scene_node",
    target: "instance:gda-1",
    risk: "high",
    args: { type: "Node2D", name: "Player" },
  };
}

function captureStderr(fn: () => void): string {
  const original = process.stderr.write;
  let text = "";
  process.stderr.write = ((chunk: string | Uint8Array) => {
    text += String(chunk);
    return true;
  }) as typeof process.stderr.write;
  try {
    fn();
  } finally {
    process.stderr.write = original;
  }
  return text;
}

describe("业务确认语义", () => {
  test("确认摘要包含工具、目标、风险与参数", () => {
    const text = confirmationText(summary());
    expect(text).toContain("scene.node.add");
    expect(text).toContain("create_scene_node");
    expect(text).toContain("instance:gda-1");
    expect(text).toContain("risk=high");
    expect(text).toContain("Node2D");
  });

  test("--confirm 只走业务确认并写入 stderr 摘要", () => {
    const opts = { confirm: true };
    expect(isConfirmed(opts)).toBe(true);
    const text = captureStderr(() => requireConfirmation(summary(), opts));
    expect(text).toContain("confirm scene.node.add");
  });

  test("缺确认无论 TTY 都输出风险摘要并抛 exit 4，不执行工具", () => {
    for (const isTTY of [true, false]) {
      const original = process.stdin.isTTY;
      Object.defineProperty(process.stdin, "isTTY", { value: isTTY, configurable: true });
      try {
        let threw = false;
        const text = captureStderr(() => {
          try {
            requireConfirmation(summary(), {});
          } catch (error) {
            threw = true;
            const record = error as { code?: number; details?: { confirmation?: ConfirmationSummary } };
            expect(record.code).toBe(ExitCode.ConfirmationRequired);
            expect(record.details?.confirmation?.tool).toBe("create_scene_node");
            expect(record.details?.confirmation?.risk).toBe("high");
          }
        });
        expect(threw).toBe(true);
        expect(text).toContain("risk=high");
        expect(text).toContain("tool=create_scene_node");
      } finally {
        Object.defineProperty(process.stdin, "isTTY", { value: original, configurable: true });
      }
    }
  });

  test("确认实现不含交互式提示与拒绝退出码", () => {
    const source = fs.readFileSync(path.join(import.meta.dir, "../src/output.ts"), "utf8");
    for (const forbidden of [
      "readline",
      "promptInteractive",
      "confirmOrDecline",
      "UserDeclinedError",
      "[y/N]",
    ]) {
      expect(source).not.toContain(forbidden);
    }
  });

  test("--confirm 作为普通参数编码后传给原生工具", () => {
    const args = { path: "res://a.tres", confirm: true };
    const encoded = encodeCallParams(args);
    expect(encoded.confirm).toBe("true");
    expect(encodeCallParams({ confirm: false }).confirm).toBe("false");
  });

  test("缺确认退出码为 4，且不再存在用户拒绝退出码 5", () => {
    expect(ExitCode.ConfirmationRequired).toBe(4);
    expect(ExitCode.Usage).toBe(3);
    expect(Object.values(ExitCode)).not.toContain(5);
  });
});
