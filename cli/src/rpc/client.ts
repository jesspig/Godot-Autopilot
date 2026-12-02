import { CliError, ExitCode, markIpcAuthRejected } from "../errors";
import { IpcSession, isAuthResponse, type GcpAuthResponse, type IpcEndpoint } from "../ipc/client";
import { probeTcp } from "../probe";

export interface JsonRpcResponse {
  id: number;
  result?: unknown;
  error?: { code: number; message?: string; data?: unknown };
}

export interface RequestProgress {
  progress: number;
  total?: number;
  message?: string;
}

export interface CallToolOptions {
  port: number;
  timeoutSec?: number;
  direct?: boolean;
  socketPath?: string;
  ipcEndpoint?: IpcEndpoint;
  traceparent?: string;
  progressSink?: (progress: RequestProgress) => void;
  inputResponses?: Record<string, unknown>;
  keepTask?: boolean;
  ipcSession?: IpcSession;
}

export const META_DIRECT_TOOLS: ReadonlySet<string> = new Set([
  "ping",
  "search_tools",
  "list_categories",
  "get_tool_detail",
  "batch_execute",
  "code_execute",
]);

const DEFAULT_TIMEOUT_SEC = 60;
const MAX_FRAME_BYTES = 4 * 1024 * 1024;
const AUTH_ERROR_CODE = 7;

export interface HandshakeInfo {
  protocol_version: string;
  capabilities: unknown;
  server_info: unknown;
}

const handshakeInfos = new Map<string, HandshakeInfo>();

function endpointKey(endpoint: IpcEndpoint): string {
  if (endpoint.kind === "pipe") return `pipe:${endpoint.name ?? ""}`;
  if (endpoint.kind === "tcp") return `tcp:${endpoint.host ?? "127.0.0.1"}:${endpoint.port ?? 0}`;
  return `socket:${endpoint.path ?? ""}`;
}

export function getHandshakeInfo(port: number): HandshakeInfo | null {
  return handshakeInfos.get(`tcp:127.0.0.1:${port}`) ?? null;
}

export async function ensureConnection(port: number, timeoutSec = DEFAULT_TIMEOUT_SEC): Promise<void> {
  if (!(await probeTcp("127.0.0.1", port, timeoutSec * 1000))) {
    throw new CliError(
      ExitCode.Transport,
      `cannot reach the native control plane on port ${port}.`,
      "Open the editor with the plugin enabled, then verify the target with 'gda status --json'.",
    );
  }
}

let nextRequestId = 1;

function checkAuthResponse(endpoint: IpcEndpoint, response: GcpAuthResponse): void {
  if (response.status === "ok") {
    handshakeInfos.set(endpointKey(endpoint), {
      protocol_version: "gcp-native",
      capabilities: {},
      server_info: {},
    });
    return;
  }
  const code = typeof response.error === "number" ? response.error : AUTH_ERROR_CODE;
  const detail = response.error_message === "" ? "token rejected" : response.error_message;
  throw markIpcAuthRejected(new CliError(
    ExitCode.Transport,
    "IPC authentication failed: " + detail + " (code " + String(code) + ").",
    "Check the IPC token in the instance registry; no unauthenticated channel is used.",
  ));
}

async function authenticateSession(session: IpcSession, endpoint: IpcEndpoint, timeoutMs: number): Promise<void> {
  const response = await session.authenticate(endpoint.token ?? "", timeoutMs);
  if (!isAuthResponse(response)) {
    throw new CliError(ExitCode.Transport, "the native IPC server did not return an auth_response frame.");
  }
  checkAuthResponse(endpoint, response);
}

function progressFromFrame(frame: Record<string, unknown>): RequestProgress | null {
  if (frame.method !== "notifications/progress") return null;
  const params = frame.params;
  if (params === null || typeof params !== "object" || Array.isArray(params)) return null;
  const record = params as { progress?: unknown; total?: unknown; message?: unknown };
  if (typeof record.progress !== "number") return null;
  return {
    progress: record.progress,
    total: typeof record.total === "number" ? record.total : undefined,
    message: typeof record.message === "string" ? record.message : undefined,
  };
}

export async function callTool(
  name: string,
  args: Record<string, unknown>,
  opts: CallToolOptions,
): Promise<JsonRpcResponse> {
  const params: Record<string, unknown> = opts.direct === true
    ? { name, arguments: args }
    : { name: "call_tool", arguments: { name, arguments: args } };
  const response = await request("tools/call", params, opts);
  if (opts.keepTask === true) return response;
  const result = response.result;
  if (result === null || typeof result !== "object" || Array.isArray(result)) return response;
  const record = result as { resultType?: unknown; taskId?: unknown; status?: unknown };
  const taskId = typeof record.taskId === "string" ? record.taskId : "";
  if (record.resultType !== "task" && taskId === "") return response;
  return await waitForTask(response, taskId, opts);
}

async function waitForTask(
  initial: JsonRpcResponse,
  taskId: string,
  opts: CallToolOptions,
): Promise<JsonRpcResponse> {
  if (taskId === "") {
    return { id: initial.id, error: { code: -32000, message: "task result is missing taskId" } };
  }
  const timeoutMs = (opts.timeoutSec ?? DEFAULT_TIMEOUT_SEC) * 1000;
  const deadline = Date.now() + timeoutMs;
  for (;;) {
    const polled = await request("tasks/get", { taskId }, { ...opts, keepTask: true });
    if (polled.error !== undefined) return polled;
    const result = polled.result;
    if (result === null || typeof result !== "object" || Array.isArray(result)) {
      return { id: initial.id, error: { code: -32000, message: "invalid tasks/get result" } };
    }
    const task = result as {
      status?: unknown;
      result?: unknown;
      error?: unknown;
      statusMessage?: unknown;
    };
    const status = typeof task.status === "string" ? task.status : "";
    if (status === "completed") {
      return { id: initial.id, result: task.result ?? { content: [] } };
    }
    if (status === "failed" || status === "cancelled") {
      const errorRecord =
        task.error !== null && typeof task.error === "object" && !Array.isArray(task.error)
          ? (task.error as { code?: unknown; message?: unknown; data?: unknown })
          : null;
      const code =
        errorRecord !== null && typeof errorRecord.code === "number" ? errorRecord.code : -32000;
      const message =
        errorRecord !== null && typeof errorRecord.message === "string"
          ? errorRecord.message
          : typeof task.statusMessage === "string"
            ? task.statusMessage
            : `task ${status}`;
      const data = errorRecord !== null ? errorRecord.data : undefined;
      return {
        id: initial.id,
        error: data !== undefined ? { code, message, data } : { code, message },
      };
    }
    if (Date.now() >= deadline) {
      return { id: initial.id, error: { code: -32000, message: `task ${taskId} timed out` } };
    }
    await new Promise((resolve) => setTimeout(resolve, 250));
  }
}

function endpointFor(opts: CallToolOptions): IpcEndpoint {
  if (opts.ipcEndpoint !== undefined) return opts.ipcEndpoint;
  if (opts.socketPath !== undefined) return { path: opts.socketPath };
  return { kind: "tcp", host: "127.0.0.1", port: opts.port };
}

export async function request(
  method: string,
  params: Record<string, unknown>,
  opts: CallToolOptions,
): Promise<JsonRpcResponse> {
  const endpoint = endpointFor(opts);
  if (endpoint.kind === "tcp" && (!Number.isInteger(endpoint.port) || (endpoint.port ?? 0) < 1)) {
    throw new CliError(
      ExitCode.Transport,
      "a native TCP endpoint requires a valid port.",
      "Pass --id, --project or --socket to select a running instance.",
    );
  }
  const timeoutMs = (opts.timeoutSec ?? DEFAULT_TIMEOUT_SEC) * 1000;
  const requestParams: Record<string, unknown> = { ...params };
  if (opts.inputResponses !== undefined) {
    requestParams.inputResponses = opts.inputResponses;
  }
  if (opts.traceparent !== undefined && opts.traceparent !== "") {
    const meta = requestParams._meta;
    requestParams._meta = {
      ...(meta !== null && typeof meta === "object" && !Array.isArray(meta) ? meta : {}),
      traceparent: opts.traceparent,
    };
  }
  const body = JSON.stringify({ jsonrpc: "2.0", method, params: requestParams });
  if (Buffer.byteLength(body, "utf8") > MAX_FRAME_BYTES) {
    throw new CliError(ExitCode.Transport, `request body exceeds 4 MiB (${Buffer.byteLength(body, "utf8")} bytes).`);
  }

  if (opts.ipcSession !== undefined) {
    const id = nextRequestId++;
    return await opts.ipcSession.request({ jsonrpc: "2.0", id, method, params: requestParams });
  }

  const session = new IpcSession(endpoint, timeoutMs, (frame) => {
    if (opts.progressSink === undefined) return;
    const progress = progressFromFrame(frame);
    if (progress !== null) opts.progressSink(progress);
  });
  try {
    await session.open();
    await authenticateSession(session, endpoint, timeoutMs);
    const id = nextRequestId++;
    return await session.request({ jsonrpc: "2.0", id, method, params: requestParams });
  } finally {
    session.close();
  }
}

export async function createBatchIpcSession(
  endpoint: IpcEndpoint,
  timeoutMs: number,
): Promise<IpcSession> {
  const session = new IpcSession(endpoint, timeoutMs);
  try {
    await session.open();
    await authenticateSession(session, endpoint, timeoutMs);
    return session;
  } catch (error) {
    session.close();
    throw error;
  }
}

export function closeBatchIpcSession(session: IpcSession): void {
  session.close();
}
