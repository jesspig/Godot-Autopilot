import { spawnSync } from "node:child_process";
import fs from "node:fs";
import path from "node:path";

import { ROOT } from "./guard_support";

type Counts = { total: number; layers: Map<string, number>; groups: Map<string, number> };
type Baseline = { total: number; layers: Record<string, number>; groups: Record<string, number> };

const LAYERS: ReadonlyArray<{ name: string; label: string }> = [
  { name: "guard", label: "guard" },
  { name: "unit", label: "unit" },
  { name: "boundary", label: "boundary" },
  { name: "integration", label: "integration" },
  { name: "cli", label: "cli" },
  { name: "cli_unit", label: "cli_unit" },
  { name: "cli_contract", label: "cli_contract" },
  { name: "gcp_contract", label: "gcp_contract" },
];
const GROUPS: ReadonlyArray<{ name: string; label: string; parts: string[] }> = [
  { name: "unit|boundary", label: "unit|boundary", parts: ["unit", "boundary"] },
];
const BASELINE_FILE = path.join(ROOT, "tests", "data", "test_inventory_baseline.json");

function parseTotal(stdout: string): number {
  const match = /Total Tests:\s*(\d+)/.exec(stdout);
  return match === null ? Number.NaN : Number(match[1]);
}

function ctestCount(preset: string | null, label: string | null): number {
  const args: string[] = [];
  if (preset !== null) args.push("--preset", preset);
  args.push("-N");
  if (label !== null) args.push("-L", label);
  const proc = spawnSync("ctest", args, { encoding: "utf8" });
  if (proc.error !== undefined) throw proc.error;
  if (proc.status !== 0) {
    throw new Error("ctest " + args.join(" ") + " exited " + proc.status + ": " + (proc.stderr ?? ""));
  }
  const count = parseTotal(proc.stdout ?? "");
  if (Number.isNaN(count)) throw new Error("ctest " + args.join(" ") + " emitted no Total Tests line");
  return count;
}

function collect(preset: string | null): Counts {
  const layers = new Map<string, number>();
  for (const layer of LAYERS) layers.set(layer.name, ctestCount(preset, "^" + layer.label + "$"));
  const groups = new Map<string, number>();
  for (const group of GROUPS) groups.set(group.name, ctestCount(preset, "^(" + group.parts.join("|") + ")$"));
  return { total: ctestCount(preset, null), layers, groups };
}

function readBaseline(): Baseline {
  const parsed: unknown = JSON.parse(fs.readFileSync(BASELINE_FILE, "utf8"));
  if (parsed === null || typeof parsed !== "object") throw new Error("invalid test inventory baseline");
  const value = parsed as Record<string, unknown>;
  if (typeof value.total !== "number" || value.layers === null || typeof value.layers !== "object" || value.groups === null || typeof value.groups !== "object") {
    throw new Error("invalid test inventory baseline shape");
  }
  return { total: value.total, layers: value.layers as Record<string, number>, groups: value.groups as Record<string, number> };
}

function writeBaseline(counts: Counts): void {
  const value: Baseline = {
    total: counts.total,
    layers: Object.fromEntries([...counts.layers].sort(([a], [b]) => a.localeCompare(b))),
    groups: Object.fromEntries([...counts.groups].sort(([a], [b]) => a.localeCompare(b))),
  };
  fs.writeFileSync(BASELINE_FILE, JSON.stringify({ schema: 1, source: "ctest --preset debug -N", ...value }, null, 2) + "\n", "utf8");
}

function evaluate(counts: Counts, baseline: Baseline): string[] {
  const errors: string[] = [];
  if (counts.total < baseline.total) {
    errors.push("total " + counts.total + " dropped below runtime baseline " + baseline.total);
  }
  let sum = 0;
  for (const layer of LAYERS) {
    const count = counts.layers.get(layer.name);
    if (count === undefined || Number.isNaN(count)) {
      errors.push(layer.name + " has no runtime count");
      continue;
    }
    sum += count;
    const expected = baseline.layers[layer.name];
    if (expected === undefined) errors.push(layer.name + " has no runtime baseline");
    else if (count < expected) errors.push(layer.name + " " + count + " dropped below runtime baseline " + expected);
  }
  if (sum !== counts.total) errors.push("layer sum " + sum + " != ctest total " + counts.total);
  for (const group of GROUPS) {
    const unionCount = counts.groups.get(group.name);
    const partSum = group.parts.reduce((acc, name) => acc + (counts.layers.get(name) ?? 0), 0);
    if (unionCount === undefined || Number.isNaN(unionCount)) {
      errors.push(group.name + " has no runtime count");
    } else if (unionCount !== partSum) {
      errors.push(group.name + " union " + unionCount + " != recursive part sum " + partSum);
    }
    const expected = baseline.groups[group.name];
    if (expected === undefined) errors.push(group.name + " has no runtime baseline");
    else if (unionCount !== undefined && unionCount < expected) {
      errors.push(group.name + " " + unionCount + " dropped below runtime baseline " + expected);
    }
  }
  return errors;
}

function report(counts: Counts, baseline: Baseline): void {
  console.log("layer             count    baseline");
  for (const layer of LAYERS) {
    console.log(layer.name.padEnd(17) + String(counts.layers.get(layer.name) ?? 0).padStart(5) + String(baseline.layers[layer.name] ?? 0).padStart(11));
  }
  for (const group of GROUPS) {
    console.log(group.name.padEnd(17) + String(counts.groups.get(group.name) ?? 0).padStart(5) + String(baseline.groups[group.name] ?? 0).padStart(11));
  }
  console.log("sum=" + [...counts.layers.values()].reduce((a, b) => a + b, 0) + " total=" + counts.total + " baseline_total=" + baseline.total);
}

function selfTest(): boolean {
  const baseline: Baseline = {
    total: 12,
    layers: { guard: 1, unit: 2, boundary: 3, integration: 2, cli: 1, cli_unit: 1, cli_contract: 1, gcp_contract: 1 },
    groups: { "unit|boundary": 5 },
  };
  const counts: Counts = {
    total: baseline.total,
    layers: new Map(Object.entries(baseline.layers)),
    groups: new Map(Object.entries(baseline.groups)),
  };
  if (evaluate(counts, baseline).length !== 0) {
    console.error("self-test baseline failed");
    return false;
  }
  const deleted = new Map(counts.layers);
  deleted.set("unit", 1);
  const deletionErrors = evaluate({ total: 9, layers: deleted, groups: new Map(counts.groups) }, baseline);
  if (!deletionErrors.some((error) => error.includes("unit 1 dropped below runtime baseline 2"))) {
    console.error("self-test deleted-case expectation failed: " + deletionErrors.join("; "));
    return false;
  }
  const conservation = evaluate({ total: 13, layers: new Map(counts.layers), groups: new Map(counts.groups) }, baseline);
  if (!conservation.some((error) => error.includes("layer sum 12 != ctest total 13"))) {
    console.error("self-test conservation expectation failed: " + conservation.join("; "));
    return false;
  }
  const partition = evaluate({ total: 12, layers: new Map(counts.layers), groups: new Map([["unit|boundary", 4]]) }, baseline);
  if (!partition.some((error) => error.includes("union 4 != recursive part sum 5"))) {
    console.error("self-test recursion expectation failed: " + partition.join("; "));
    return false;
  }
  console.log("self-test: baseline pass / deleted-case fail / conservation fail / recursion fail -> OK");
  return true;
}

function main(): number {
  const argv = process.argv.slice(2);
  if (argv.includes("--self-test")) return selfTest() ? 0 : 1;
  let preset: string | null = null;
  const idx = argv.indexOf("--preset");
  if (idx >= 0) preset = argv[idx + 1] ?? null;
  if (idx >= 0 && preset === null) {
    console.error("--preset requires a value");
    return 1;
  }
  const counts = collect(preset);
  if (argv.includes("--update-baseline")) {
    writeBaseline(counts);
    report(counts, readBaseline());
    console.log("test inventory baseline updated from runtime ctest output");
    return 0;
  }
  const baseline = readBaseline();
  report(counts, baseline);
  const errors = evaluate(counts, baseline);
  if (errors.length !== 0) {
    for (const error of errors) console.error("::error::" + error);
    return 1;
  }
  console.log("test inventory OK");
  return 0;
}

process.exitCode = main();
