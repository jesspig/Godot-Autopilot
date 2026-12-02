import fs from "node:fs";
import path from "node:path";

import { gdaRoot, projectPathKey } from "./platform";
import { cachedEndpointAlive } from "./probe";

export const PLUGIN_INDEX_FILE = "instances.json";
export const DEFAULT_HOST = "127.0.0.1";
export const NATIVE_IPC_PROTOCOL = "gda-ipc-v1";

export interface PluginInstanceRecord {
  instanceId: string;
  port: number | null;
  pid: number | null;
  projectPath: string;
  ipcEndpoint: IpcEndpointRecord | null;
  startedAt: number;
  version: string;
  portSource?: string;
}

export interface IpcEndpointRecord {
  kind: "unix" | "tcp" | "pipe";
  path: string;
  name: string;
  host: string;
  port: number | null;
  token: string;
  protocol: string;
  framing: string;
  auth: string;
  version: number;
  dev: number | null;
  ino: number | null;
  pid: number | null;
  createdAt: number | null;
}

export function pluginIndexPath(): string {
  return path.join(gdaRoot(), PLUGIN_INDEX_FILE);
}

export function readPluginInstanceIndex(): PluginInstanceRecord[] {
  const records: PluginInstanceRecord[] = [];
  try {
    const projects = path.join(gdaRoot(), "projects");
    for (const project of fs.readdirSync(projects, { withFileTypes: true })) {
      if (!project.isDirectory()) continue;
      const instances = path.join(projects, project.name, "instances");
      let files: string[];
      try {
        files = fs.readdirSync(instances);
      } catch {
        continue;
      }
      for (const name of files) {
        if (!name.endsWith(".json")) continue;
        let parsed: unknown;
        try {
          parsed = JSON.parse(fs.readFileSync(path.join(instances, name), "utf8"));
        } catch {
          continue;
        }
        const record = parseRecord(parsed);
        if (record !== null) records.push(record);
      }
    }
  } catch {
    return records;
  }
  if (records.length > 0) return records;
  let raw: string;
  try {
    raw = fs.readFileSync(pluginIndexPath(), "utf8");
  } catch {
    return records;
  }
  let parsed: unknown;
  try {
    parsed = JSON.parse(raw);
  } catch {
    return records;
  }
  for (const item of extractItems(parsed)) {
    const record = parseRecord(item);
    if (record !== null) records.push(record);
  }
  return records;
}

export function findPluginRecordByProject(projectPath: string): PluginInstanceRecord | undefined {
  const key = projectPathKey(projectPath);
  const matched = readPluginInstanceIndex().filter(
    (r) => r.projectPath !== "" && projectPathKey(r.projectPath) === key,
  );
  return pickPreferred(matched);
}

export function findPluginRecordByPort(port: number): PluginInstanceRecord | undefined {
  const matched = readPluginInstanceIndex().filter(
    (r) => r.port === port || r.ipcEndpoint?.port === port,
  );
  return pickPreferred(matched);
}

function pickPreferred(records: PluginInstanceRecord[]): PluginInstanceRecord | undefined {
  if (records.length === 0) return undefined;
  const endpointAlive = records.filter((record) => {
    const port = record.port ?? record.ipcEndpoint?.port ?? null;
    return port !== null && cachedEndpointAlive(port) === true;
  });
  const pool = endpointAlive.length > 0 ? endpointAlive : records;
  return pool.reduce((best, current) => (current.startedAt > best.startedAt ? current : best));
}

function extractItems(parsed: unknown): unknown[] {
  if (Array.isArray(parsed)) return parsed;
  if (typeof parsed !== "object" || parsed === null) return [];
  const doc = parsed as Record<string, unknown>;
  for (const key of ["instances", "records"]) {
    const value = doc[key];
    if (Array.isArray(value)) return value;
  }
  return [];
}

function parseRecord(item: unknown): PluginInstanceRecord | null {
  if (typeof item !== "object" || item === null || Array.isArray(item)) return null;
  const doc = item as Record<string, unknown>;
  const endpoints = readObject(doc["endpoints"]);
  const sharedPort = readPort(doc) ?? readEndpointPort(endpoints["ipc"]);
  return {
    instanceId: readString(doc, ["instance_id", "instanceId", "id"]) ?? "",
    port: sharedPort,
    pid: readNumber(doc, ["pid"]),
    projectPath: readString(doc, ["project_path", "projectPath", "project"]) ?? "",
    ipcEndpoint: parseIpcEndpoint(endpoints["ipc"]),
    startedAt: readNumber(doc, ["started_at", "startedAt"]) ?? 0,
    version: readString(doc, ["version"]) ?? "",
    portSource: readString(doc, ["port_source", "portSource"]) ?? "",
  };
}

function parseIpcEndpoint(raw: unknown): IpcEndpointRecord | null {
  const doc = readObject(raw);
  const kindText = readString(doc, ["kind"]);
  const path = readString(doc, ["path"]) ?? "";
  const host = readString(doc, ["host"]) ?? "";
  const name = readString(doc, ["name"]) ?? "";
  const port = readPort(doc);
  const kind: "unix" | "tcp" | "pipe" =
    kindText === "tcp" || kindText === "pipe"
      ? kindText
      : path !== ""
        ? "unix"
        : port !== null
          ? "tcp"
          : "unix";
  if (kind === "unix" && path === "") return null;
  if (kind === "tcp" && (host === "" || port === null)) return null;
  if (kind === "pipe" && name === "") return null;
  return {
    kind,
    path,
    name,
    host,
    port,
    token: readString(doc, ["token", "auth_token"]) ?? "",
    protocol: readString(doc, ["protocol"]) ?? NATIVE_IPC_PROTOCOL,
    framing: readString(doc, ["framing"]) ?? "length-prefixed-json",
    auth: readString(doc, ["auth"]) ?? "token",
    version: readNumber(doc, ["version"]) ?? 1,
    dev: readNumber(doc, ["dev"]),
    ino: readNumber(doc, ["ino"]),
    pid: readNumber(doc, ["pid"]),
    createdAt: readNumber(doc, ["created_at", "createdAt"]),
  };
}

function readObject(value: unknown): Record<string, unknown> {
  if (typeof value !== "object" || value === null || Array.isArray(value)) return {};
  return value as Record<string, unknown>;
}

function readString(doc: Record<string, unknown>, keys: string[]): string | undefined {
  for (const key of keys) {
    const value = doc[key];
    if (typeof value === "string" && value.trim() !== "") return value;
  }
  return undefined;
}

function readNumber(doc: Record<string, unknown>, keys: string[]): number | null {
  for (const key of keys) {
    const value = doc[key];
    if (typeof value === "number" && Number.isFinite(value)) return value;
    if (typeof value === "string" && /^\d+$/.test(value.trim())) return Number(value.trim());
  }
  return null;
}

function readPort(doc: Record<string, unknown>): number | null {
  const value = readNumber(doc, ["port"]);
  if (value === null) return null;
  if (!Number.isInteger(value) || value < 1 || value > 65535) return null;
  return value;
}

function readEndpointPort(raw: unknown): number | null {
  const doc = readObject(raw);
  if (Object.keys(doc).length === 0) return null;
  return readPort(doc);
}
