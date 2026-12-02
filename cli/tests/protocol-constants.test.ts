import { describe, expect, test } from "bun:test";
import fs from "node:fs";
import path from "node:path";

import { NATIVE_IPC_PROTOCOL } from "../src/instances";
import { loadAuthFixture } from "./support/native-ipc";

const fixturePath = path.resolve(process.cwd(), "tests/contract/fixtures/protocol.json");
const fixture = JSON.parse(fs.readFileSync(fixturePath, "utf8")) as {
  envelope_version: number;
  ipc_protocol: string;
  cli_ipc_protocol: string;
  ipc_framing: string;
  ipc_version: number;
  handshake_protocol_version: string;
};

describe("协议常量单源守卫", () => {
  test("CLI 默认 IPC 协议与共享夹具一致", () => {
    expect(NATIVE_IPC_PROTOCOL).toBe(fixture.cli_ipc_protocol);
  });

  test("假服务器登记使用夹具中的原生协议值", () => {
    const helper = fs.readFileSync(path.join(import.meta.dir, "support/native-ipc.ts"), "utf8");
    expect(helper).toContain(`protocol: "${fixture.ipc_protocol}"`);
    expect(helper).toContain(`framing: "${fixture.ipc_framing}"`);
    expect(helper).toContain(`version: ${fixture.ipc_version}`);
  });

  test("认证夹具包版本与共享夹具协议版本一致", () => {
    const response = loadAuthFixture("auth_response.json");
    expect(response.v).toBe(fixture.envelope_version);
    expect(String(response.v)).toBe(fixture.handshake_protocol_version);
  });

  test("CLI 原生信封版本与共享夹具一致", () => {
    const discovery = fs.readFileSync(path.join(import.meta.dir, "../src/discovery.ts"), "utf8");
    expect(discovery).toContain(`const GCP_VERSION = ${fixture.envelope_version};`);
  });
});
