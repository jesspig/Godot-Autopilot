import { readPluginInstanceIndex } from "./instances";
import { parseProbeLevel, probeNativeEndpoint, type ProbeLevel } from "./probe";
import { projectPathKey } from "./platform";
import { isAlive } from "./process";
import { findLiveByProject } from "./registry";

export const MULTI_INSTANCE_ENV = "GODOT_AUTOPILOT_ALLOW_MULTI_INSTANCE";

export const MULTI_INSTANCE_ENABLED_VALUES = ["1", "true", "on", "yes"] as const;

function isAsciiFlagSpace(code: number): boolean {
  return code === 0x20 || code === 0x09 || code === 0x0a || code === 0x0d || code === 0x0b || code === 0x0c;
}

export function normalizeFlagValue(raw: string): string {
  let begin = 0;
  let end = raw.length;
  while (begin < end && isAsciiFlagSpace(raw.charCodeAt(begin))) begin += 1;
  while (end > begin && isAsciiFlagSpace(raw.charCodeAt(end - 1))) end -= 1;
  let value = "";
  for (let index = begin; index < end; index += 1) {
    const code = raw.charCodeAt(index);
    value += String.fromCharCode(code >= 0x41 && code <= 0x5a ? code + 0x20 : code);
  }
  return value;
}

export type ActiveInstanceSource = "cli-registry" | "plugin-index";

export interface ActiveInstance {
  source: ActiveInstanceSource;
  port: number | null;
  pid: number | null;
  instanceId: string | null;
}

export function multiInstanceAllowed(): boolean {
  const raw = process.env[MULTI_INSTANCE_ENV];
  if (raw === undefined) return false;
  return (MULTI_INSTANCE_ENABLED_VALUES as readonly string[]).includes(normalizeFlagValue(raw));
}

export function resolveProbeLevel(probeText: string | undefined): ProbeLevel {
  return parseProbeLevel(probeText);
}

export async function detectActiveInstance(
  projectDir: string,
  level: ProbeLevel = "light",
): Promise<ActiveInstance | undefined> {
  const registered = findLiveByProject(projectDir);
  if (registered !== undefined) {
    return {
      source: "cli-registry",
      port: registered.port,
      pid: registered.pid,
      instanceId: registered.id,
    };
  }
  return await detectLivePluginInstance(projectDir, level);
}

async function detectLivePluginInstance(
  projectDir: string,
  level: ProbeLevel,
): Promise<ActiveInstance | undefined> {
  const key = projectPathKey(projectDir);
  for (const record of readPluginInstanceIndex()) {
    if (record.projectPath === "") continue;
    if (projectPathKey(record.projectPath) !== key) continue;
    if (record.pid === null || !isAlive(record.pid)) continue;
    const ipc = record.ipcEndpoint;
    const endpoint = ipc !== null
      ? { ...ipc, port: ipc.port ?? 0 }
      : record.port === null
        ? null
        : { kind: "tcp" as const, host: "127.0.0.1", port: record.port };
    if (endpoint === null) continue;
    const alive = await probeNativeEndpoint(endpoint, level);
    if (!alive) continue;
    return {
      source: "plugin-index",
      port: record.port,
      pid: record.pid,
      instanceId: record.instanceId === "" ? null : record.instanceId,
    };
  }
  return undefined;
}

export function describeInstance(active: ActiveInstance): string {
  const port = active.port === null ? "an unknown port" : `port ${active.port}`;
  const pid = active.pid === null ? "an unknown pid" : `pid ${active.pid}`;
  return `${port} (${pid})`;
}
