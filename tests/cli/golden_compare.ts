import fs from "node:fs";
import path from "node:path";

import { createIsolation, runCase, type Runner } from "./golden_env";
import { normalizeText } from "./golden_normalize";

const ROOT = process.cwd();
const DEFAULT_GOLDEN = path.join(ROOT, "tests", "data", "cli_golden");
const DEFAULT_TIMEOUT_MS = 25000;

interface GoldenRecord {
  id: string;
  kind: string;
  argv: string[];
  exit: number | null;
  stdout: string;
  stderr: string;
}

interface DiffEntry {
  id: string;
  kind: string;
  argv: string[];
  field: string;
  expected: string;
  actual: string;
  offset: number;
}

interface CompareReport {
  schema_version: number;
  target: string;
  golden: string;
  total: number;
  passed: number;
  failed: number;
  exit_mismatch: number;
  stdout_mismatch: number;
  stderr_mismatch: number;
  diffs: DiffEntry[];
}

function parseArgs(argv: string[]): {
  exe: string | null;
  golden: string;
  filter: string | null;
  report: string | null;
  maxDiffs: number;
} {
  let exe: string | null = null;
  let golden = DEFAULT_GOLDEN;
  let filter: string | null = null;
  let report: string | null = null;
  let maxDiffs = 20;
  for (let index = 0; index < argv.length; index += 1) {
    const token = argv[index];
    const next = argv[index + 1];
    if (token === "--exe" && next !== undefined) {
      exe = path.resolve(next);
      index += 1;
    } else if (token === "--golden" && next !== undefined) {
      golden = path.resolve(next);
      index += 1;
    } else if (token === "--filter" && next !== undefined) {
      filter = next;
      index += 1;
    } else if (token === "--report" && next !== undefined) {
      report = path.resolve(next);
      index += 1;
    } else if (token === "--max-diffs" && next !== undefined) {
      maxDiffs = Number(next);
      index += 1;
    } else {
      throw new Error("usage: golden_compare.ts [--exe <path>] [--golden <dir>] [--filter <regex>] [--report <path>] [--max-diffs <n>]");
    }
  }
  return { exe, golden, filter, report, maxDiffs };
}

function loadGolden(dir: string): GoldenRecord[] {
  const file = path.join(dir, "golden.jsonl");
  const text = fs.readFileSync(file, "utf8");
  const records: GoldenRecord[] = [];
  for (const raw of text.split("\n")) {
    if (raw.trim() === "") continue;
    records.push(JSON.parse(raw) as GoldenRecord);
  }
  return records;
}

function firstDifference(expected: string, actual: string): number {
  const limit = Math.min(expected.length, actual.length);
  for (let index = 0; index < limit; index += 1) {
    if (expected[index] !== actual[index]) return index;
  }
  return limit;
}

function window(text: string, offset: number): string {
  const start = Math.max(0, offset - 40);
  const end = Math.min(text.length, offset + 120);
  return JSON.stringify(text.slice(start, end));
}

function compareOne(runner: Runner, item: GoldenRecord, timeoutMs: number): DiffEntry[] {
  const diffs: DiffEntry[] = [];
  const isolation = createIsolation("compare");
  try {
    const result = runCase(runner, isolation, item.argv, timeoutMs);
    const stdout = normalizeText(result.stdout, isolation.root);
    const stderr = normalizeText(result.stderr, isolation.root);
    if (result.exit !== item.exit) {
      diffs.push({
        id: item.id,
        kind: item.kind,
        argv: item.argv,
        field: "exit",
        expected: String(item.exit),
        actual: String(result.exit),
        offset: 0,
      });
    }
    if (stdout !== item.stdout) {
      const offset = firstDifference(item.stdout, stdout);
      diffs.push({
        id: item.id,
        kind: item.kind,
        argv: item.argv,
        field: "stdout",
        expected: window(item.stdout, offset),
        actual: window(stdout, offset),
        offset,
      });
    }
    if (stderr !== item.stderr) {
      const offset = firstDifference(item.stderr, stderr);
      diffs.push({
        id: item.id,
        kind: item.kind,
        argv: item.argv,
        field: "stderr",
        expected: window(item.stderr, offset),
        actual: window(stderr, offset),
        offset,
      });
    }
  } finally {
    isolation.cleanup();
  }
  return diffs;
}

function buildReport(runner: Runner, records: GoldenRecord[], goldenDir: string, maxDiffs: number): CompareReport {
  const diffs: DiffEntry[] = [];
  let exitMismatch = 0;
  let stdoutMismatch = 0;
  let stderrMismatch = 0;
  for (const item of records) {
    const itemDiffs = compareOne(runner, item, DEFAULT_TIMEOUT_MS);
    for (const entry of itemDiffs) {
      if (entry.field === "exit") exitMismatch += 1;
      if (entry.field === "stdout") stdoutMismatch += 1;
      if (entry.field === "stderr") stderrMismatch += 1;
    }
    if (diffs.length < maxDiffs) diffs.push(...itemDiffs.slice(0, maxDiffs - diffs.length));
    if (itemDiffs.length === 0) continue;
    process.stderr.write("[golden] diff: " + item.id + " (" + itemDiffs.map((entry) => entry.field).join(",") + ")\n");
  }
  const failingIds = new Set(diffs.map((entry) => entry.id));
  return {
    schema_version: 1,
    target: runner.label,
    golden: path.relative(ROOT, goldenDir).split(path.sep).join("/"),
    total: records.length,
    passed: records.length - failingIds.size,
    failed: failingIds.size,
    exit_mismatch: exitMismatch,
    stdout_mismatch: stdoutMismatch,
    stderr_mismatch: stderrMismatch,
    diffs,
  };
}

function main(): number {
  const args = parseArgs(process.argv.slice(2));
  const defaultExe = path.join(ROOT, "build", "debug", process.platform === "win32" ? "gda-cpp.exe" : "gda-cpp");
  const runner: Runner =
    args.exe === null
      ? { command: defaultExe, prefixArgs: [], label: path.relative(ROOT, defaultExe).split(path.sep).join("/") }
      : { command: args.exe, prefixArgs: [], label: path.relative(ROOT, args.exe).split(path.sep).join("/") };
  const all = loadGolden(args.golden);
  const pattern = args.filter === null ? null : new RegExp(args.filter);
  const selected = pattern === null ? all : all.filter((item) => pattern.test(item.id));
  const report = buildReport(runner, selected, args.golden, args.maxDiffs);
  if (args.report !== null) {
    fs.mkdirSync(path.dirname(args.report), { recursive: true });
    fs.writeFileSync(args.report, JSON.stringify(report, null, 2) + "\n", "utf8");
  }
  for (const entry of report.diffs) {
    process.stdout.write("--- " + entry.id + " [" + entry.field + "] offset=" + String(entry.offset) + "\n");
    process.stdout.write("  argv:     " + entry.argv.join(" ") + "\n");
    process.stdout.write("  expected: " + entry.expected + "\n");
    process.stdout.write("  actual:   " + entry.actual + "\n");
  }
  process.stdout.write(
    "[golden] target=" + report.target +
      " total=" + String(report.total) +
      " passed=" + String(report.passed) +
      " failed=" + String(report.failed) +
      " exit_diff=" + String(report.exit_mismatch) +
      " stdout_diff=" + String(report.stdout_mismatch) +
      " stderr_diff=" + String(report.stderr_mismatch) + "\n",
  );
  return report.failed === 0 ? 0 : 1;
}

if (import.meta.main) process.exitCode = main();
