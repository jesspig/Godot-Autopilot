import fs from "node:fs";
import os from "node:os";
import path from "node:path";

export const CAPTURE_ROOT_PLACEHOLDER = "<ROOT>";

const WINDOWS_PASSTHROUGH = ["SystemRoot", "SystemDrive", "windir", "ComSpec"];

export interface Runner {
  command: string;
  prefixArgs: string[];
  label: string;
}

export interface RunResult {
  exit: number | null;
  stdout: string;
  stderr: string;
  timedOut: boolean;
}

export interface Isolation {
  root: string;
  env: Record<string, string>;
  cleanup: () => void;
}

function passthroughSource(base: NodeJS.ProcessEnv): Record<string, string> {
  const kept: Record<string, string> = {};
  for (const key of WINDOWS_PASSTHROUGH) {
    const value = base[key];
    if (value !== undefined && value !== "") kept[key] = value;
  }
  return kept;
}

function ensureDir(target: string): string {
  fs.mkdirSync(target, { recursive: true });
  return target;
}

export function createIsolation(label: string): Isolation {
  const base = process.env.GDA_GOLDEN_ROOT;
  const parent = base !== undefined && base !== "" ? base : os.tmpdir();
  fs.mkdirSync(parent, { recursive: true });
  const root = fs.mkdtempSync(path.join(parent, "gda-golden-" + label + "-"));
  const home = ensureDir(path.join(root, "home"));
  const appdata = ensureDir(path.join(root, "appdata"));
  const tmp = ensureDir(path.join(root, "tmp"));
  const bin = ensureDir(path.join(root, "bin"));
  ensureDir(path.join(root, "cli-home"));
  ensureDir(path.join(root, "userdata"));
  const env: Record<string, string> = {
    ...passthroughSource(process.env),
    PATH: bin,
    HOME: home,
    USERPROFILE: home,
    APPDATA: appdata,
    LOCALAPPDATA: appdata,
    TEMP: tmp,
    TMP: tmp,
    TMPDIR: tmp,
    GODOT_AUTOPILOT_HOME: home,
    GODOT_AUTOPILOT_CLI_HOME: path.join(root, "cli-home"),
    GODOT_AUTOPILOT_USERDATA: path.join(root, "userdata"),
    LANG: "C.UTF-8",
    LC_ALL: "C.UTF-8",
    TZ: "UTC",
  };
  return {
    root,
    env,
    cleanup: () => {
      try {
        fs.rmSync(root, { recursive: true, force: true, maxRetries: 5, retryDelay: 50 });
      } catch {
      }
    },
  };
}

export function runCase(runner: Runner, isolation: Isolation, argv: string[], timeoutMs: number): RunResult {
  const result = Bun.spawnSync({
    cmd: [runner.command, ...runner.prefixArgs, ...argv],
    cwd: isolation.root,
    env: isolation.env,
    stdout: "pipe",
    stderr: "pipe",
    timeout: timeoutMs,
  });
  const decoder = new TextDecoder("utf-8", { fatal: false });
  const timedOut = result.exitCode === null;
  return {
    exit: result.exitCode,
    stdout: decoder.decode(result.stdout ?? new Uint8Array()),
    stderr: decoder.decode(result.stderr ?? new Uint8Array()),
    timedOut,
  };
}

export function readJsonFile<T>(file: string): T {
  return JSON.parse(fs.readFileSync(file, "utf8")) as T;
}
