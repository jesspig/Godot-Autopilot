import { CliError, ExitCode } from "./errors";

export interface GlobalOptions {
  portText?: string;
  id?: string;
  project?: string;
  pretty?: boolean;
  raw?: boolean;
  timeoutText?: string;
  authTimeoutText?: string;
  category?: string;
  tagsText?: string;
  tag?: string[];
  include?: string[];
  artifactText?: string;
  pathText?: string;
  sourceText?: string;
  offline?: boolean;
  withCsharpRuntime?: boolean;
  check?: boolean;
  confirm?: boolean;
  argsJson?: string;
  argsFile?: string;
  saveImages?: string;
  help?: boolean;
  version?: boolean;
  godot?: string;
  waitText?: string;
  tailText?: string;
  headless?: boolean;
  play?: boolean;
  noImport?: boolean;
  force?: boolean;
  forceStop?: boolean;
  forceAny?: boolean;
  forceClear?: boolean;
  forceInstall?: boolean;
  probe?: string;
  file?: string;
  reportFile?: string;
  skillFile?: string;
  inputFile?: string;
  all?: boolean;
  allProjects?: boolean;
  allBuckets?: boolean;
  projectsView?: boolean;
  stale?: boolean;
  socketText?: string;
  formatText?: string;
  exportFormat?: string;
  slowText?: string;
  limitText?: string;
  saveText?: string;
  intervalText?: string;
  progress?: boolean;
  callWait?: boolean;
  docsFile?: string;
  section?: string;
  member?: string;
  kind?: string;
  engine?: string;
  classFilter?: string;
  full?: boolean;
  prune?: boolean;
  [key: string]: string | number | boolean | string[] | undefined;
}

export interface FlagMigration {
  from: string;
  to: string;
  reason: string;
  message?: string;
}

export const FLAG_MIGRATIONS: ReadonlyArray<FlagMigration> = [
  { from: "--direct", to: "gda tool call", reason: "one generic call surface" },
  { from: "--input", to: "--confirm", reason: "business confirmation replaces interactive input responses" },
  { from: "--async", to: "gda job", reason: "jobs are a first-class command group" },
  { from: "--json", to: "--format json", reason: "one output format flag with a compatibility alias" },
  { from: "--force", to: "--force-stop / --force-clear / --force-install", reason: "one meaning per command" },
  { from: "--all", to: "--all-projects / --all-buckets", reason: "one meaning per command" },
  { from: "--file", to: "--report-file / --skill-file / --input-file", reason: "one meaning per command" },
  { from: "--probe", to: "--probe-level / --probe-port", reason: "one meaning per command" },
  { from: "--format (trace export)", to: "--export-format", reason: "output format and export format separated" },
  { from: "--legacy-output", to: "--format json", reason: "one output format flag" },
  { from: "--protocol", to: "--socket", reason: "native IPC endpoints replace text protocol" },
  { from: "--port", to: "--id or --project", reason: "port-based addressing removed", message: "--port 不再支持；请使用 --id 或 --project" },
];

export function flagMigrationMessage(name: string): string | undefined {
  const entry = FLAG_MIGRATIONS.find((migration) => migration.from === name);
  if (entry === undefined) return undefined;
  return entry.message ?? `${name} has been renamed to ${entry.to}; use ${entry.to} instead.`;
}

export function parseProbePort(text: string): number {
  const value = text.trim();
  const port = /^\d+$/.test(value) ? Number(value) : Number.NaN;
  if (!Number.isInteger(port) || port < 1 || port > 65535) {
    throw new CliError(ExitCode.Usage, `--probe-port for list must be a port in 1-65535, got: ${text}`);
  }
  return port;
}

export function probeLevel(text: string | undefined): "light" | "strict" {
  if (text === undefined || text === "light") return "light";
  if (text === "strict") return "strict";
  throw new CliError(ExitCode.Usage, `--probe-level must be light or strict, got: ${text}`);
}
