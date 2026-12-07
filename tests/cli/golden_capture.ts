import fs from "node:fs";
import path from "node:path";

import { createIsolation, runCase, type Runner } from "./golden_env";
import { NORMALIZATION_RULES, normalizeText } from "./golden_normalize";

const ROOT = process.cwd();
const DEFAULT_OUT = path.join(ROOT, "tests", "data", "cli_golden");
const DEFAULT_CLI = path.join(ROOT, "cli", "bin", "gda.ts");
const DEFAULT_TIMEOUT_MS = 25000;

const UNSAFE_COMMANDS: ReadonlyArray<{ path: string; reason: string }> = [
  { path: "docs.class", reason: "触发引擎文档同步（网络/导出），离线不确定" },
  { path: "docs.member", reason: "触发引擎文档同步（网络/导出），离线不确定" },
  { path: "docs.search", reason: "触发引擎文档同步（网络/导出），离线不确定" },
  { path: "docs.sync", reason: "下载并导出引擎文档，属网络长任务" },
  { path: "editor.start", reason: "拉起真实 Godot 编辑器进程" },
  { path: "project.open", reason: "拉起真实 Godot 编辑器并执行导入" },
];

const DEFERRED_ERROR_PATHS: ReadonlyArray<{ id: string; reason: string }> = [
  {
    id: "err.confirmation-required",
    reason: "确认语义在实例解析之后求值，离线无实例时先返回 TRANSPORT_FAILURE；由 T-17 用 mock IPC 会话补采",
  },
];

const VARIANT_COMMANDS = [
  "cache.list",
  "docs.status",
  "editor.list",
  "logs.list",
  "skills.list",
  "trace.list",
];

interface ManifestCommand {
  path: string;
  group: string;
  subcommand: string;
  positional: Array<{ name: string; type: string; required: boolean }>;
}

interface ManifestGroup {
  name: string;
  description: string;
}

interface SourceManifest {
  data: {
    group_count: number;
    command_count: number;
    groups: ManifestGroup[];
    commands: ManifestCommand[];
    aliases: Array<{ from: string; to: string }>;
  };
}

interface GoldenCase {
  id: string;
  kind: string;
  argv: string[];
}

interface GoldenRecord {
  id: string;
  kind: string;
  argv: string[];
  exit: number | null;
  stdout: string;
  stderr: string;
}

interface SkippedCase {
  id: string;
  reason: string;
}

export interface GoldenManifest {
  schema_version: number;
  generated_by: string;
  source_cli: string;
  cli_version: string;
  group_count: number;
  command_count: number;
  case_count: number;
  top_level_count: number;
  error_path_count: number;
  kinds: Record<string, number>;
  commands: string[];
  top_level: string[];
  unsafe_skipped: SkippedCase[];
  deferred: readonly { id: string; reason: string }[];
  normalization: readonly string[];
  env_keys: string[];
}

function parseArgs(argv: string[]): {
  out: string;
  cli: string;
  timeoutMs: number;
  filter: string | null;
} {
  let out = DEFAULT_OUT;
  let cli = DEFAULT_CLI;
  let timeoutMs = DEFAULT_TIMEOUT_MS;
  let filter: string | null = null;
  for (let index = 0; index < argv.length; index += 1) {
    const token = argv[index];
    const next = argv[index + 1];
    if (token === "--out" && next !== undefined) {
      out = path.resolve(next);
      index += 1;
    } else if (token === "--cli" && next !== undefined) {
      cli = path.resolve(next);
      index += 1;
    } else if (token === "--timeout-ms" && next !== undefined) {
      timeoutMs = Number(next);
      index += 1;
    } else if (token === "--filter" && next !== undefined) {
      filter = next;
      index += 1;
    } else {
      throw new Error("usage: golden_capture.ts [--out <dir>] [--cli <path>] [--timeout-ms <n>] [--filter <regex>]");
    }
  }
  return { out, cli, timeoutMs, filter };
}

function placeholders(command: ManifestCommand): string[] {
  const values: string[] = [];
  for (const entry of command.positional) {
    if (entry.required !== true) continue;
    values.push(entry.type === "number" ? "1" : "X");
  }
  return values;
}

function topLevelEntries(aliases: Array<{ from: string; to: string }>): string[] {
  const names = aliases
    .map((entry) => entry.from)
    .filter((name) => !name.includes(" ") && name !== "diagnose");
  names.push("batch");
  return names.sort((a, b) => a.localeCompare(b));
}

function buildCases(manifest: SourceManifest): { cases: GoldenCase[]; topLevel: string[] } {
  const commands = manifest.data.commands;
  const unsafe = new Set(UNSAFE_COMMANDS.map((entry) => entry.path));
  const topLevel = topLevelEntries(manifest.data.aliases);
  const cases: GoldenCase[] = [];

  for (const command of commands) {
    cases.push({
      id: "cmd." + command.path + ".help",
      kind: "command.help",
      argv: [command.group, command.subcommand, "--help"],
    });
    if (!unsafe.has(command.path)) {
      cases.push({
        id: "cmd." + command.path + ".base",
        kind: "command.base",
        argv: [command.group, command.subcommand, ...placeholders(command)],
      });
    }
  }
  for (const group of manifest.data.groups) {
    cases.push({ id: "group." + group.name + ".help", kind: "group.help", argv: [group.name, "--help"] });
  }
  for (const name of topLevel) {
    cases.push({ id: "top." + name + ".help", kind: "top.level", argv: [name, "--help"] });
  }
  cases.push({ id: "root.help", kind: "root.help", argv: ["--help"] });
  cases.push({ id: "root.version", kind: "root.version", argv: ["--version"] });
  cases.push({ id: "root.commands-json", kind: "root.manifest", argv: ["commands", "--json"] });

  cases.push({ id: "err.no-instance", kind: "error.path", argv: ["editor", "status"] });
  cases.push({ id: "err.unknown-command", kind: "error.path", argv: ["nosuchcommand"] });
  cases.push({ id: "err.missing-positional", kind: "error.path", argv: ["script", "create"] });
  cases.push({ id: "err.unknown-flag", kind: "error.path", argv: ["editor", "status", "--nope"] });
  cases.push({ id: "err.retired-port", kind: "error.path", argv: ["editor", "status", "--port", "6505"] });
  cases.push({ id: "err.bad-format", kind: "error.path", argv: ["editor", "list", "--format", "yaml"] });

  for (const command of VARIANT_COMMANDS) {
    const spec = commands.find((entry) => entry.path === command);
    if (spec === undefined) continue;
    cases.push({
      id: "variant.pretty." + command,
      kind: "variant.pretty",
      argv: [spec.group, spec.subcommand, "--pretty"],
    });
    cases.push({
      id: "variant.raw." + command,
      kind: "variant.raw",
      argv: [spec.group, spec.subcommand, "--raw"],
    });
  }
  return { cases, topLevel };
}

function countKinds(records: GoldenRecord[]): Record<string, number> {
  const counts: Record<string, number> = {};
  for (const record of records) counts[record.kind] = (counts[record.kind] ?? 0) + 1;
  return counts;
}

function readCliVersion(runner: Runner, timeoutMs: number): string {
  const isolation = createIsolation("version");
  try {
    const result = runCase(runner, isolation, ["--version"], timeoutMs);
    const parsed = JSON.parse(result.stdout) as { data?: { version?: string } };
    return parsed.data?.version ?? "";
  } finally {
    isolation.cleanup();
  }
}

function readSourceManifest(runner: Runner, timeoutMs: number): SourceManifest {
  const isolation = createIsolation("manifest");
  try {
    const result = runCase(runner, isolation, ["commands", "--json"], timeoutMs);
    if (result.exit !== 0) {
      throw new Error("commands --json failed with exit " + String(result.exit) + ": " + result.stderr.slice(0, 400));
    }
    return JSON.parse(result.stdout) as SourceManifest;
  } finally {
    isolation.cleanup();
  }
}

function runAll(runner: Runner, cases: GoldenCase[], timeoutMs: number): { records: GoldenRecord[]; skipped: SkippedCase[] } {
  const isolation = createIsolation("capture");
  const records: GoldenRecord[] = [];
  const skipped: SkippedCase[] = [];
  try {
    for (const item of cases) {
      const result = runCase(runner, isolation, item.argv, timeoutMs);
      if (result.timedOut) {
        skipped.push({ id: item.id, reason: "超过 " + String(timeoutMs) + " ms 未结束，按不安全用例跳过" });
        process.stderr.write("[golden] timeout, skipped: " + item.id + "\n");
        continue;
      }
      records.push({
        id: item.id,
        kind: item.kind,
        argv: item.argv,
        exit: result.exit,
        stdout: normalizeText(result.stdout, isolation.root),
        stderr: normalizeText(result.stderr, isolation.root),
      });
    }
  } finally {
    isolation.cleanup();
  }
  return { records, skipped };
}

export function buildGolden(runner: Runner, out: string, timeoutMs: number, filter: string | null): GoldenManifest {
  const source = readSourceManifest(runner, timeoutMs);
  const built = buildCases(source);
  const selected = filter === null ? built.cases : built.cases.filter((item) => new RegExp(filter).test(item.id));
  const executed = runAll(runner, selected, timeoutMs);
  const records = executed.records.sort((a, b) => a.id.localeCompare(b.id));
  const unsafe = UNSAFE_COMMANDS.map((entry) => ({ id: "cmd." + entry.path + ".base", reason: entry.reason }));
  const keyIsolation = createIsolation("keys");
  const envKeys = Object.keys(keyIsolation.env).sort();
  keyIsolation.cleanup();
  const manifest: GoldenManifest = {
    schema_version: 1,
    generated_by: "tests/cli/golden_capture.ts",
    source_cli: path.relative(ROOT, runner.prefixArgs[0] ?? "").split(path.sep).join("/"),
    cli_version: readCliVersion(runner, timeoutMs),
    group_count: source.data.group_count,
    command_count: source.data.command_count,
    case_count: records.length,
    top_level_count: built.topLevel.length,
    error_path_count: records.filter((record) => record.kind === "error.path").length,
    kinds: countKinds(records),
    commands: source.data.commands.map((entry) => entry.path).sort((a, b) => a.localeCompare(b)),
    top_level: built.topLevel,
    unsafe_skipped: [...unsafe, ...executed.skipped],
    deferred: DEFERRED_ERROR_PATHS,
    normalization: NORMALIZATION_RULES,
    env_keys: envKeys,
  };
  fs.mkdirSync(out, { recursive: true });
  fs.writeFileSync(path.join(out, "manifest.json"), JSON.stringify(manifest, null, 2) + "\n", "utf8");
  const lines = records.map((record) => JSON.stringify(record));
  fs.writeFileSync(path.join(out, "golden.jsonl"), lines.join("\n") + "\n", "utf8");
  return manifest;
}

function main(): number {
  const args = parseArgs(process.argv.slice(2));
  const runner: Runner = { command: args.cli, prefixArgs: [], label: path.relative(ROOT, args.cli).split(path.sep).join("/") };
  const manifest = buildGolden(runner, args.out, args.timeoutMs, args.filter);
  const kinds = Object.entries(manifest.kinds)
    .map(([kind, count]) => kind + "=" + String(count))
    .join(" ");
  process.stdout.write(
    "[golden] cases=" + String(manifest.case_count) +
      " commands=" + String(manifest.command_count) +
      " groups=" + String(manifest.group_count) +
      " top_level=" + String(manifest.top_level_count) +
      " error_paths=" + String(manifest.error_path_count) + "\n",
  );
  process.stdout.write("[golden] kinds: " + kinds + "\n");
  process.stdout.write("[golden] out: " + path.relative(ROOT, args.out).split(path.sep).join("/") + "\n");
  return 0;
}

if (import.meta.main) process.exitCode = main();
