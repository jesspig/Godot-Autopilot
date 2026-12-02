import fs from "node:fs";
import net from "node:net";
import path from "node:path";

const AUTH_FIXTURE_DIR = path.resolve(process.cwd(), "tests/contract/fixtures");

import { gdaRoot } from "../../src/platform";
import { stateDir } from "../../src/registry";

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

export function registerNativeServer(port: number, token = "test-token"): void {
  const root = gdaRoot();
  fs.mkdirSync(root, { recursive: true });
  const id = "gda-test-native-" + String(port);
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
  const indexFile = path.join(root, "instances.json");
  const doc = fs.existsSync(indexFile)
    ? JSON.parse(fs.readFileSync(indexFile, "utf8"))
    : { instances: [] };
  doc.instances = (doc.instances ?? []).filter(
    (item: { instance_id?: string }) => item.instance_id !== id,
  );
  doc.instances.push(record);
  doc.instances.push({
    instance_id: id,
    pid: record.pid,
    port,
    project_path: record.project_path,
    started_at: record.started_at,
  });
  fs.writeFileSync(indexFile, JSON.stringify(doc, null, 2));
  const cliDir = stateDir();
  fs.mkdirSync(cliDir, { recursive: true });
  const cliFile = path.join(cliDir, "instances.json");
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
  const indexFile = path.join(gdaRoot(), "instances.json");
  if (fs.existsSync(indexFile)) {
    const doc = JSON.parse(fs.readFileSync(indexFile, "utf8"));
    const id = "gda-test-native-" + String(port);
    doc.instances = (doc.instances ?? []).filter(
      (item: { instance_id?: string | number }) =>
        item.instance_id !== id && item.instance_id !== port,
    );
    fs.writeFileSync(indexFile, JSON.stringify(doc, null, 2));
  }
  const cliDir = path.join(gdaRoot(), "cli-test-" + String(port));
  fs.rmSync(cliDir, { recursive: true, force: true });
}

function encodeFrame(value: unknown): Buffer {
  const payload = Buffer.from(JSON.stringify(value), "utf8");
  const header = Buffer.alloc(4);
  header.writeUInt32BE(payload.length, 0);
  return Buffer.concat([header, payload]);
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

export function rpcResult(id: unknown, result: unknown): Record<string, unknown> {
  return { jsonrpc: "2.0", id, result };
}

export function rpcError(id: unknown, code: number, message: string, data?: unknown): Record<string, unknown> {
  return { jsonrpc: "2.0", id, error: data === undefined ? { code, message } : { code, message, data } };
}

export function contentResult(id: unknown, business: unknown, isError = false): Record<string, unknown> {
  return rpcResult(id, {
    isError,
    content: [{ type: "text", text: JSON.stringify(business) }],
  });
}

export function rawResult(id: unknown, business: unknown): Record<string, unknown> {
  return rpcResult(id, { content: [{ type: "text", text: JSON.stringify(business) }] });
}
