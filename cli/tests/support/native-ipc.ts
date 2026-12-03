import fs from "node:fs";
import net from "node:net";
import path from "node:path";

const AUTH_FIXTURE_DIR = path.resolve(process.cwd(), "tests/contract/fixtures");

import { gdaHome, gdaRoot } from "../../src/platform";
import { stateDir } from "../../src/registry";
import { removePluginInstances, writePluginInstances } from "./plugin-instances";

export type NativeRequest = Record<string, unknown> & {
  jsonrpc?: string;
  id?: number;
  method?: string;
  params?: Record<string, unknown>;
};

export type NativeSend = (frame: unknown) => void;

export interface NativeServer {
  port: number;
  requests: NativeRequest[];
  close(): Promise<void>;
}

const registeredInstances = new Map<number, string>();

export function registerNativeServer(
  port: number,
  token = "test-token",
  instanceId = "gda-test-native-" + String(port),
): void {
  registeredInstances.set(port, instanceId);
  const root = gdaRoot();
  const home = gdaHome();
  fs.mkdirSync(root, { recursive: true });
  const id = instanceId;
  const record = {
    instance_id: id,
    pid: process.pid,
    project_path: process.cwd(),
    endpoints: {
      ipc: {
        kind: "tcp",
        host: "127.0.0.1",
        port,
        token,
        protocol: "gcp-native",
        framing: "length-prefixed-json",
        auth: "token",
        version: 1,
      },
    },
    gda_home: root,
    started_at: Math.floor(Date.now() / 1000),
    version: "0.3.3-dev",
  };
  writePluginInstances(home, [record]);
  const cliDir = stateDir();
  fs.mkdirSync(cliDir, { recursive: true });
  const cliFile = path.join(cliDir, "cli-instances.json");
  const cliDoc = fs.existsSync(cliFile)
    ? JSON.parse(fs.readFileSync(cliFile, "utf8"))
    : { instances: [] };
  cliDoc.instances = (cliDoc.instances ?? []).filter(
    (item: { id?: string }) => item.id !== id,
  );
  cliDoc.instances.push({
    id,
    project: record.project_path,
    port,
    pid: record.pid,
    startedAt: "",
    headless: true,
    godot: "",
    log: "",
  });
  fs.writeFileSync(cliFile, JSON.stringify(cliDoc, null, 2));
}

export function unregisterNativeServer(port: number): void {
  const instanceId = registeredInstances.get(port) ?? "gda-test-native-" + String(port);
  registeredInstances.delete(port);
  removePluginInstances(gdaHome());
  const cliFile = path.join(stateDir(), "cli-instances.json");
  try {
    const doc = JSON.parse(fs.readFileSync(cliFile, "utf8")) as { instances?: Array<{ id?: unknown }> };
    doc.instances = (doc.instances ?? []).filter((item) => item.id !== instanceId);
    fs.writeFileSync(cliFile, JSON.stringify(doc, null, 2));
  } catch {
    return;
  }
}

function encodeFrame(value: unknown): Buffer {
  const payload = Buffer.from(JSON.stringify(value), "utf8");
  const header = Buffer.alloc(4);
  header.writeUInt32BE(payload.length, 0);
  return Buffer.concat([header, payload]);
}

export function encodeNativeFrame(value: unknown): Buffer {
  return encodeFrame(value);
}

export function nativeAuthResponse(): Record<string, unknown> {
  return loadAuthFixture("auth_response.json");
}

export async function startNativeServer(
  handler: (message: NativeRequest, socket: net.Socket, send: NativeSend) => void | Promise<void>,
): Promise<NativeServer> {
  const sockets = new Set<net.Socket>();
  const requests: NativeRequest[] = [];
  const server = net.createServer((socket) => {
    sockets.add(socket);
    socket.once("close", () => sockets.delete(socket));
    let buffer = Buffer.alloc(0);
    const send: NativeSend = (frame) => {
      if (!socket.destroyed) socket.write(encodeFrame(frame));
    };
    socket.on("data", (chunk: Buffer) => {
      buffer = Buffer.concat([buffer, chunk]);
      while (buffer.length >= 4) {
        const size = buffer.readUInt32BE(0);
        if (size > 4 * 1024 * 1024) return;
        if (buffer.length < 4 + size) return;
        const text = buffer.subarray(4, 4 + size).toString("utf8");
        buffer = buffer.subarray(4 + size);
        let message: NativeRequest;
        try {
          message = JSON.parse(text) as NativeRequest;
        } catch {
          continue;
        }
        requests.push(message);
        void handler(message, socket, send);
      }
    });
  });
  await new Promise<void>((resolve, reject) => {
    server.once("error", reject);
    server.listen(0, "127.0.0.1", resolve);
  });
  const address = server.address();
  if (address === null || typeof address === "string") {
    await new Promise<void>((resolve) => server.close(() => resolve()));
    throw new Error("native test server did not expose a port");
  }
  registerNativeServer(address.port);
  return {
    port: address.port,
    requests,
    close: async () => {
      unregisterNativeServer(address.port);
      for (const socket of Array.from(sockets)) socket.destroy();
      return new Promise<void>((resolve) => server.close(() => resolve()));
    },
  };
}

export function loadAuthFixture(name: string): Record<string, unknown> {
  return JSON.parse(fs.readFileSync(path.join(AUTH_FIXTURE_DIR, name), "utf8")) as Record<string, unknown>;
}

export function fixtureToken(): string {
  const request = loadAuthFixture("auth_request.json");
  const params = request.params;
  if (params === null || typeof params !== "object" || Array.isArray(params)) {
    throw new Error("auth_request.json has no token params");
  }
  const token = (params as Record<string, unknown>)["gda_token"];
  if (typeof token !== "string" || token === "") {
    throw new Error("auth_request.json has no gda_token");
  }
  return token;
}

export interface ContractServer {
  port: number;
  instanceId: string;
  close(): Promise<void>;
}

export async function startContractServer(options: {
  serverPath: string;
  fixtureDir: string;
  instanceId: string;
  token: string;
  timeoutMs?: number;
}): Promise<ContractServer> {
  const child = Bun.spawn([options.serverPath, options.fixtureDir], {
    stdout: "pipe",
    stderr: "pipe",
  });
  const timeoutMs = options.timeoutMs ?? 10_000;
  const timer = setTimeout(() => child.kill(), timeoutMs);
  const reader = child.stdout.getReader();
  const decoder = new TextDecoder();
  let text = "";
  try {
    for (;;) {
      const chunk = await reader.read();
      if (chunk.done) break;
      text += decoder.decode(chunk.value, { stream: true });
      const found = /port=(\d+)/.exec(text);
      if (found !== null) {
        const port = Number(found[1]);
        registerNativeServer(port, options.token, options.instanceId);
        clearTimeout(timer);
        return {
          port,
          instanceId: options.instanceId,
          close: async () => {
            child.kill();
            try {
              await child.exited;
            } catch {
              return;
            }
            unregisterNativeServer(port);
          },
        };
      }
    }
  } finally {
    clearTimeout(timer);
  }
  child.kill();
  let stderr = "";
  try {
    stderr = await new Response(child.stderr).text();
  } catch {
    stderr = "";
  }
  throw new Error("contract server did not report a port: " + text + " " + stderr);
}

export function isAuthFrame(message: NativeRequest): boolean {
  return message.kind === "auth";
}

export function authToken(message: NativeRequest): unknown {
  const params = message.params;
  if (params === null || typeof params !== "object" || Array.isArray(params)) return undefined;
  return (params as Record<string, unknown>)["gda_token"];
}

export function authOk(message: NativeRequest, send: NativeSend): void {
  void message;
  send(loadAuthFixture("auth_response.json"));
}

export function authReject(message: NativeRequest, send: NativeSend): void {
  void message;
  send(loadAuthFixture("auth_reject.json"));
}

export function sendHandshake(message: NativeRequest, send: NativeSend, version = "1"): void {
  void version;
  if (isAuthFrame(message)) authOk(message, send);
}

export function gcpResultResponse(id: unknown, business: unknown): Record<string, unknown> {
  return {
    v: 1,
    kind: "response",
    id: `r-${String(id)}`,
    request_id: id,
    status: "ok",
    error: 0,
    error_message: "",
    params: [{ key: "result", value: JSON.stringify(business) }],
  };
}

export function gcpErrorResponse(
  id: unknown,
  code: number,
  message: string,
): Record<string, unknown> {
  return {
    v: 1,
    kind: "response",
    id: `r-${String(id)}`,
    request_id: id,
    status: "error",
    error: code,
    error_message: message,
    params: [],
  };
}

export function gcpStatusResponse(
  id: unknown,
  status: string,
  business: unknown = {},
): Record<string, unknown> {
  return {
    v: 1,
    kind: "response",
    id: `r-${String(id)}`,
    request_id: id,
    status,
    error: 0,
    error_message: "",
    params: [{ key: "result", value: JSON.stringify(business) }],
  };
}

export function rpcResult(id: unknown, result: unknown): Record<string, unknown> {
  return gcpResultResponse(id, result);
}

export function rpcError(id: unknown, code: number, message: string, data?: unknown): Record<string, unknown> {
  const detail = data === undefined ? message : `${message} ${JSON.stringify(data)}`;
  return gcpErrorResponse(id, code, detail);
}

export function contentResult(id: unknown, business: unknown, isError = false): Record<string, unknown> {
  if (isError) {
    const message = typeof business === "string"
      ? business
      : typeof (business as { message?: unknown } | null)?.message === "string"
        ? String((business as { message: string }).message)
        : "tool-level failure";
    return gcpErrorResponse(id, -32000, message);
  }
  return gcpResultResponse(id, business);
}

export function rawResult(id: unknown, business: unknown): Record<string, unknown> {
  return gcpResultResponse(id, business);
}
