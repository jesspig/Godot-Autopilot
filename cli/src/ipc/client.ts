export type IpcKind = "unix" | "tcp" | "pipe";

export interface GcpAuthFrame {
  v: number;
  kind: "auth";
  id: string;
  params: { gda_token: string };
}

export interface GcpAuthResponse {
  v: number;
  kind: "auth_response";
  id: string;
  request_id?: string;
  status: string;
  error: number;
  error_message: string;
}

export function buildAuthFrame(token: string, id = "auth-1"): GcpAuthFrame {
  return { v: 1, kind: "auth", id, params: { gda_token: token } };
}

export function isAuthResponse(value: unknown): value is GcpAuthResponse {
  return value !== null && typeof value === "object" && !Array.isArray(value) &&
    (value as { kind?: unknown }).kind === "auth_response";
}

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

