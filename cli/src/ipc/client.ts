import net from "node:net";

import { CliError, ExitCode, markIpcRequestSent } from "../errors";
import type { JsonRpcResponse } from "../rpc/client";

export type IpcKind = "unix" | "tcp" | "pipe";

export interface IpcEndpoint {
  kind?: IpcKind;
  path?: string;
  name?: string;
  host?: string;
  port?: number;
  token?: string;
  framing?: string;
  timeoutMs?: number;
}

const DEFAULT_TIMEOUT_MS = 60_000;
const MAX_FRAME_BYTES = 4 * 1024 * 1024;

function endpointLabel(endpoint: IpcEndpoint): string {
  if (endpoint.kind === "tcp") {
    return `tcp ${endpoint.host ?? "127.0.0.1"}:${endpoint.port ?? 0}`;
  }
  if (endpoint.kind === "pipe") {
    return `pipe ${endpoint.name ?? ""}`;
  }
  return `socket ${endpoint.path ?? ""}`;
}

function assertLoopbackEndpoint(endpoint: IpcEndpoint): void {
  if (endpoint.kind !== "tcp") return;
  const host = (endpoint.host ?? "127.0.0.1").trim();
  const loopback = host === "" || host === "127.0.0.1" || host === "localhost" ||
    host === "::1" || host === "[::1]";
  if (!loopback) {
    throw new CliError(
      ExitCode.Transport,
      "refusing non-loopback IPC endpoint " + endpointLabel(endpoint) + "; only local instances are allowed.",
    );
  }
}

function connectOptions(endpoint: IpcEndpoint): net.NetConnectOpts {
  if (endpoint.kind === "tcp") {
    assertLoopbackEndpoint(endpoint);
    return { host: endpoint.host ?? "127.0.0.1", port: endpoint.port ?? 0 };
  }
  if (endpoint.kind === "pipe") {
    return { path: `\\\\.\\pipe\\${endpoint.name ?? ""}` };
  }
  return { path: endpoint.path ?? "" };
}

function encodeFrame(text: string): Buffer {
  const payload = Buffer.from(text, "utf8");
  const header = Buffer.alloc(4);
  header.writeUInt32BE(payload.length, 0);
  return Buffer.concat([header, payload]);
}

interface DecodedFrames {
  frames: string[];
  remainder: Buffer;
  overflow: boolean;
}

function decodeFrames(buffer: Buffer): DecodedFrames {
  const frames: string[] = [];
  let offset = 0;
  while (buffer.length - offset >= 4) {
    const size = buffer.readUInt32BE(offset);
    if (size > MAX_FRAME_BYTES) {
      return { frames, remainder: Buffer.alloc(0), overflow: true };
    }
    if (buffer.length - offset - 4 < size) {
      break;
    }
    frames.push(buffer.subarray(offset + 4, offset + 4 + size).toString("utf8"));
    offset += 4 + size;
  }
  return { frames, remainder: buffer.subarray(offset), overflow: false };
}

function mapSocketError(error: NodeJS.ErrnoException, endpoint: IpcEndpoint): CliError {
  const suffix = ` (${endpointLabel(endpoint)})`;
  switch (error.code) {
    case "ENOENT":
      return new CliError(
        ExitCode.Transport,
        `the IPC endpoint does not exist${suffix}; the editor may be closed or the plugin did not bind the channel.`,
        "Retry with --id or --project, or check that the editor is running with the plugin enabled.",
      );
    case "ECONNREFUSED":
      return new CliError(
        ExitCode.Transport,
        `the IPC endpoint refused the connection${suffix}; the editor may be shutting down.`,
        "Retry after confirming the instance is still running with --id."
      );
    case "EACCES":
      return new CliError(ExitCode.Transport, `permission denied connecting to the IPC endpoint${suffix}.`);
    default:
      return new CliError(
        ExitCode.Transport,
        `IPC connection failed${suffix}: ${error.message ?? "unknown error"}`,
      );
  }
}

interface PendingRequest {
  resolve: (response: JsonRpcResponse) => void;
  reject: (error: Error) => void;
  timer: ReturnType<typeof setTimeout>;
}

export class IpcSession {
  private socket: net.Socket | null = null;
  private buffer: Buffer = Buffer.alloc(0);
  private nextId = 1;
  private readonly pending = new Map<number, PendingRequest>();
  private readonly endpoint: IpcEndpoint;
  private readonly timeoutMs: number;
  private readonly notificationSink: (frame: Record<string, unknown>) => void;

  constructor(
    endpoint: string | IpcEndpoint,
    timeoutMs: number = DEFAULT_TIMEOUT_MS,
    notificationSink: (frame: Record<string, unknown>) => void = () => {},
  ) {
    this.endpoint = typeof endpoint === "string" ? { path: endpoint } : endpoint;
    this.timeoutMs = this.endpoint.timeoutMs ?? timeoutMs;
    this.notificationSink = notificationSink;
  }

  open(): Promise<void> {
    return new Promise((resolve, reject) => {
      const socket = net.createConnection(connectOptions(this.endpoint));
      this.socket = socket;
      let opened = false;
      socket.once("connect", () => {
        opened = true;
        resolve();
      });
      socket.once("error", (error: NodeJS.ErrnoException) => {
        const mapped = mapSocketError(error, this.endpoint);
        if (!opened) reject(mapped);
        this.failAll(mapped);
      });
      socket.once("close", () => {
        const error = new CliError(
          ExitCode.Transport,
          `the IPC connection closed (${endpointLabel(this.endpoint)}).`,
        );
        if (!opened) reject(error);
        this.failAll(error);
      });
      socket.on("data", (chunk: Buffer) => {
        this.onData(chunk);
      });
    });
  }

  private onData(chunk: Buffer): void {
    this.buffer = Buffer.concat([this.buffer, chunk]);
    const decoded = decodeFrames(this.buffer);
    this.buffer = decoded.remainder;
    if (decoded.overflow) {
      this.failAll(new CliError(ExitCode.Transport, "the IPC response exceeds the 4 MiB frame limit."));
      return;
    }
    for (const text of decoded.frames) {
      let parsed: JsonRpcResponse;
      try {
        parsed = JSON.parse(text) as JsonRpcResponse;
      } catch {
        this.failAll(new CliError(ExitCode.Transport, "the IPC server returned a frame that is not valid JSON."));
        return;
      }
      const record = parsed as unknown as Record<string, unknown>;
      const id = typeof parsed.id === "number" ? parsed.id : null;
      const entry = id === null ? undefined : this.pending.get(id);
      if (entry === undefined || id === null) {
        if (typeof record.method === "string") {
          this.notificationSink(record);
        }
        continue;
      }
      clearTimeout(entry.timer);
      this.pending.delete(id);
      entry.resolve(parsed);
    }
  }

  request(envelope: Record<string, unknown>): Promise<JsonRpcResponse> {
    if (this.socket === null) {
      return Promise.reject(new CliError(ExitCode.Transport, "the IPC session is not open."));
    }
    const id = typeof envelope.id === "number" ? envelope.id : this.nextId++;
    const text = JSON.stringify({ ...envelope, id });
    if (Buffer.byteLength(text, "utf8") > MAX_FRAME_BYTES) {
      return Promise.reject(new CliError(ExitCode.Transport, "the IPC request exceeds the 4 MiB frame limit."));
    }
    const socket = this.socket;
    return new Promise<JsonRpcResponse>((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(
          markIpcRequestSent(new CliError(
            ExitCode.Transport,
            `the IPC request timed out after ${this.timeoutMs} ms (${endpointLabel(this.endpoint)}); the execution result is unknown and the call was not retried.`,
          )),
        );
      }, this.timeoutMs);
      this.pending.set(id, { resolve, reject, timer });
      socket.write(encodeFrame(text));
    });
  }

  notify(envelope: Record<string, unknown>): void {
    this.socket?.write(encodeFrame(JSON.stringify(envelope)));
  }

  close(): void {
    if (this.socket !== null) {
      this.socket.destroy();
      this.socket = null;
    }
    this.failAll(new CliError(ExitCode.Transport, "the IPC session closed."));
  }

  private failAll(error: Error): void {
    for (const [id, entry] of this.pending) {
      clearTimeout(entry.timer);
      // Every pending request has been written to the socket; losing the
      // response must not trigger a retry that could repeat side effects.
      const mapped = error instanceof CliError
        ? markIpcRequestSent(new CliError(
            error.code,
            `${error.message} The IPC request had already been sent; the execution result is unknown and the call was not retried.`,
            error.suggestion,
          ))
        : error;
      entry.reject(mapped);
      this.pending.delete(id);
    }
  }
}

export async function requestOverIpc(
  endpoint: string | IpcEndpoint,
  request: Record<string, unknown> | string,
): Promise<JsonRpcResponse> {
  const session = new IpcSession(endpoint);
  try {
    await session.open();
    const envelope =
      typeof request === "string" ? (JSON.parse(request) as Record<string, unknown>) : request;
    return await session.request(envelope);
  } finally {
    session.close();
  }
}
