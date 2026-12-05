import { describe, expect, test } from "bun:test";
import fs from "node:fs";
import path from "node:path";

import { exitCodeForGcpError, GCP_EXIT_CODES } from "../src/errors";
import { NATIVE_IPC_PROTOCOL } from "../src/instances";
import { loadAuthFixture } from "./support/native-ipc";

const fixturePath = path.resolve(process.cwd(), "tests/contract/fixtures/protocol.json");
const fixture = JSON.parse(fs.readFileSync(fixturePath, "utf8")) as {
  schema: number;
  envelope_version: number;
  ipc_protocol: string;
  cli_ipc_protocol: string;
  ipc_framing: string;
  ipc_version: number;
  handshake_protocol_version: string;
};

const errorCodesPath = path.resolve(process.cwd(), "tests/contract/fixtures/error_codes.json");
const errorCodes = JSON.parse(fs.readFileSync(errorCodesPath, "utf8")) as Record<string, number>;

function source(relative: string): string {
  return fs.readFileSync(path.join(import.meta.dir, relative), "utf8");
}

function cppErrorTable(): Map<number, number> {
  const header = fs.readFileSync(path.resolve(process.cwd(), "src/util/tool_outcome.hpp"), "utf8");
  const exitSymbols: Record<string, number> = {};
  for (const match of header.matchAll(/constexpr int (\w+) = (\d+);/g)) {
    exitSymbols[match[1]] = Number(match[2]);
  }
  const table = new Map<number, number>();
  for (const match of header.matchAll(/\{ErrorCode::\w+, (\d+), "\w+", cli_exit::(\w+)\},/g)) {
    table.set(Number(match[1]), exitSymbols[match[2]]);
  }
  return table;
}

describe("协议常量单源守卫", () => {
  test("CLI 默认 IPC 协议与共享夹具一致", () => {
    expect(NATIVE_IPC_PROTOCOL).toBe(fixture.cli_ipc_protocol);
  });

  test("假服务器登记使用夹具中的原生协议值", () => {
    const helper = source("support/native-ipc.ts");
    expect(helper).toContain(`protocol: "${fixture.ipc_protocol}"`);
    expect(helper).toContain(`framing: "${fixture.ipc_framing}"`);
    expect(helper).toContain(`version: ${fixture.ipc_version}`);
  });

  test("认证夹具包版本与共享夹具协议版本一致", () => {
    const response = loadAuthFixture("auth_response.json");
    expect(response.v).toBe(fixture.envelope_version);
    expect(String(response.v)).toBe(fixture.handshake_protocol_version);
  });

  test("CLI 所有协议与结构版本字面量引用单一常量", () => {
    const constant = source("../src/protocol-version.ts");
    expect(constant).toContain(`export const PROTOCOL_VERSION = ${fixture.envelope_version};`);
    expect(constant).toContain("export const ENVELOPE_SCHEMA_VERSION = PROTOCOL_VERSION;");
    expect(fixture.schema).toBe(fixture.envelope_version);
    expect(String(fixture.envelope_version)).toBe(fixture.handshake_protocol_version);

    const discovery = source("../src/discovery.ts");
    expect(discovery).toContain('import { PROTOCOL_VERSION } from "./protocol-version";');
    expect(discovery).toContain("v: PROTOCOL_VERSION,");
    expect(discovery).toContain("schema_version: PROTOCOL_VERSION");
    expect(discovery).not.toMatch(/const (GCP_VERSION|CATALOG_SCHEMA_VERSION)\s*=\s*\d/);

    const output = source("../src/output.ts");
    expect(output).toContain('import { ENVELOPE_SCHEMA_VERSION } from "./protocol-version";');
    expect(output).not.toContain("export const ENVELOPE_SCHEMA_VERSION = 1");

    const status = source("../src/commands/status.ts");
    expect(status).toContain("protocol_version: String(PROTOCOL_VERSION),");
    expect(status).toContain("schema_version: ENVELOPE_SCHEMA_VERSION,");
  });

  test("C++ 权威表、CLI 映射与 fixture 三表一致", () => {
    const table = cppErrorTable();
    expect(table.size).toBe(16);
    for (const [code, exit] of table) {
      expect(GCP_EXIT_CODES[code]).toBe(exit);
      expect(errorCodes[String(code)]).toBe(exit);
    }
    for (const key of Object.keys(GCP_EXIT_CODES)) {
      const code = Number(key);
      if (code > 0) expect(table.has(code)).toBe(true);
    }
    for (const code of [17, 18, 19]) {
      expect(table.get(code)).toBe(1);
      expect(GCP_EXIT_CODES[code]).toBe(1);
      expect(errorCodes[String(code)]).toBe(1);
    }
  });

  test("未知码默认退出码与 C++ tool_failure 语义一致", () => {
    const header = fs.readFileSync(path.resolve(process.cwd(), "src/util/tool_outcome.hpp"), "utf8");
    expect(header).toContain("entry == nullptr ? cli_exit::tool_failure");
    expect(exitCodeForGcpError(9999)).toBe(1);
  });

  test("JSON-RPC 负码在 CLI 与 fixture 双向一致", () => {
    for (const code of [-32000, -32602, -32601]) {
      expect(GCP_EXIT_CODES[code]).toBe(1);
      expect(errorCodes[String(code)]).toBe(1);
    }
  });
});
