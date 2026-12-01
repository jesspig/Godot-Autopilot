import { spawnSync } from "node:child_process";

type Layer = { name: string; label: string; min: number };
type Counts = { total: number; layers: Map<string, number> };

const MIN_TOTAL = 1364;
const LAYERS: Layer[] = [
  { name: "guard", label: "guard", min: 22 },
  { name: "unit|boundary", label: "unit|boundary", min: 1229 },
  { name: "integration", label: "integration", min: 94 },
  { name: "cli", label: "cli", min: 2 },
  { name: "gcp_contract", label: "gcp_contract", min: 17 },
];

function parseTotal(stdout: string): number {
  const match = /Total Tests:\s*(\d+)/.exec(stdout);
  return match === null ? 0 : Number(match[1]);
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
  return parseTotal(proc.stdout ?? "");
}

function collect(preset: string | null): Counts {
  const layers = new Map<string, number>();
  for (const layer of LAYERS) layers.set(layer.name, ctestCount(preset, layer.label));
  return { total: ctestCount(preset, null), layers };
}

function evaluate(counts: Counts): string[] {
  const errors: string[] = [];
  if (counts.total < MIN_TOTAL) {
    errors.push("total " + counts.total + " dropped below min_total " + MIN_TOTAL);
  }
  let sum = 0;
  for (const layer of LAYERS) {
    const count = counts.layers.get(layer.name) ?? 0;
    sum += count;
    if (count < layer.min) {
      errors.push(layer.name + " " + count + " dropped below min " + layer.min);
    }
  }
  if (sum !== counts.total) {
    errors.push("layer sum " + sum + " != ctest total " + counts.total);
  }
  return errors;
}

function report(counts: Counts): void {
  console.log("layer             count    min");
  for (const layer of LAYERS) {
    console.log(layer.name.padEnd(17) + String(counts.layers.get(layer.name) ?? 0).padStart(5) + String(layer.min).padStart(7));
  }
  let sum = 0;
  for (const layer of LAYERS) sum += counts.layers.get(layer.name) ?? 0;
  console.log("sum=" + sum + " total=" + counts.total + " min_total=" + MIN_TOTAL);
}

function selfTest(): boolean {
  const baseline: Counts = { total: MIN_TOTAL, layers: new Map(LAYERS.map((l) => [l.name, l.min])) };
  const pass = evaluate(baseline);
  if (pass.length !== 0) {
    console.error("self-test baseline failed: " + pass.join("; "));
    return false;
  }
  const deleted = new Map(baseline.layers);
  deleted.set("unit|boundary", (deleted.get("unit|boundary") ?? 0) - 1);
  const deletionErrors = evaluate({ total: baseline.total - 1, layers: deleted });
  const hasTotalDrop = deletionErrors.some((e) => e.includes("total " + (MIN_TOTAL - 1) + " dropped"));
  const hasLayerDrop = deletionErrors.some((e) => e.includes("unit|boundary " + (LAYERS[1].min - 1) + " dropped"));
  const hasFalseSumError = deletionErrors.some((e) => e.includes("layer sum"));
  if (!hasTotalDrop || !hasLayerDrop || hasFalseSumError) {
    console.error("self-test deleted-case expectation failed: " + deletionErrors.join("; "));
    return false;
  }
  const unlabeled = evaluate({ total: baseline.total + 1, layers: new Map(baseline.layers) });
  if (!unlabeled.some((e) => e.includes("layer sum"))) {
    console.error("self-test conservation expectation failed: " + unlabeled.join("; "));
    return false;
  }
  console.log("self-test: baseline pass / deleted-case fail / conservation fail -> OK");
  return true;
}

function main(): void {
  const argv = process.argv.slice(2);
  if (argv.includes("--self-test")) {
    if (!selfTest()) process.exit(1);
    return;
  }
  let preset: string | null = null;
  const idx = argv.indexOf("--preset");
  if (idx >= 0) preset = argv[idx + 1] ?? null;
  if (idx >= 0 && preset === null) {
    console.error("--preset requires a value");
    process.exit(1);
  }
  const counts = collect(preset);
  report(counts);
  const errors = evaluate(counts);
  if (errors.length !== 0) {
    for (const error of errors) console.error("::error::" + error);
    process.exit(1);
  }
  console.log("test inventory OK");
}

main();
