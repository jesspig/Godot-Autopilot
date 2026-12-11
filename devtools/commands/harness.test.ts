import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import { afterEach, describe, expect, spyOn, test } from "bun:test";

import { PROJECT_ROOT } from "../lib/config";

import {
  computeCoverage,
  parseTraceJsonl,
  parseRoundStartMs,
  readRoundCoverageRecords,
  readCliCoverageRecords,
  runHarnessCoverage,
  type TraceRecord,
} from "./harness";

const tempDirs: string[] = [];

afterEach(() => {
  for (const dir of tempDirs.splice(0)) fs.rmSync(dir, { recursive: true, force: true });
});

const catalog = [
  "system_status",
  "get_engine_state",
  "os_environment",
  "resource_import",
  "get_game_state",
];

function traceRecords(lines: string[]): TraceRecord[] {
  return lines
    .filter((line) => line.trim() !== "")
    .map((line) => JSON.parse(line) as TraceRecord)
    .filter((record) => record !== null && typeof record === "object");
}

describe("harness coverage discovery", () => {
  test("default discovery includes plugin and cli tool_call sources but skips lifecycle events", () => {
    const records = traceRecords([
      JSON.stringify({ source: "plugin", kind: "tool_call", tool: "system_status", ok: true, wall_start_ms: 100, wall_end_ms: 110 }),
      JSON.stringify({ source: "cli", kind: "tool_call", tool: "resource_import", ok: true, wall_start_ms: 120, wall_end_ms: 130 }),
      JSON.stringify({ source: "plugin", kind: "lifecycle", name: "session_start", ok: true, wall_start_ms: 90, wall_end_ms: 95 }),
      JSON.stringify({ source: "plugin", kind: "snapshot", name: "plugin_ready", ok: true, wall_start_ms: 96, wall_end_ms: 97 }),
    ]);
    const discovered = readRoundCoverageRecords(records);
    expect(discovered.length).toBe(2);
    expect(discovered.map((r) => r.tool)).toEqual(["system_status", "resource_import"]);
    expect(readCliCoverageRecords(records).map((r) => r.tool)).toEqual([
      "system_status",
      "resource_import",
    ]);
  });

  test("round time filtering is applied once by computeCoverage for both paths", () => {
    const records = traceRecords([
      JSON.stringify({ source: "plugin", kind: "tool_call", tool: "system_status", ok: true, wall_start_ms: 10, wall_end_ms: 20 }),
      JSON.stringify({ source: "plugin", kind: "tool_call", tool: "get_engine_state", ok: true, wall_start_ms: 200, wall_end_ms: 210 }),
    ]);
    const discovered = readRoundCoverageRecords(records);
    expect(discovered.map((r) => r.tool)).toEqual(["system_status", "get_engine_state"]);
    expect(computeCoverage(discovered, ["system_status", "get_engine_state"], 1, 100).used).toEqual([
      "get_engine_state",
    ]);
  });

  test("real default coverage path matches explicit trace on frozen snapshot", () => {
    const frozen = path.resolve(
      path.dirname(path.dirname(PROJECT_ROOT)),
      ".handoff/e2e/2026-12-10_22-37-15/trace-snapshot.jsonl",
    );
    if (!fs.existsSync(frozen)) return;
    const text = fs.readFileSync(frozen, "utf8");
    const snapshotRecords = traceRecords(text.split(/\r?\n/));
    const snapshotCatalog = [...new Set(
      snapshotRecords
        .filter((record) => record.kind === "tool_call")
        .map((record) => String(record.tool ?? record.name ?? ""))
        .filter((name) => name !== ""),
    )];
    expect(snapshotCatalog.length).toBeGreaterThan(0);
    const firstToolCall = snapshotRecords.find((record) => record.kind === "tool_call");
    expect(firstToolCall).toBeDefined();
    const firstMs = Number(firstToolCall?.wall_end_ms ?? 0);
    const firstDate = new Date(firstMs);
    const pad = (n: number) => String(n).padStart(2, "0");
    const roundName = `${firstDate.getFullYear()}-${pad(firstDate.getMonth() + 1)}-${pad(
      firstDate.getDate(),
    )}_${pad(firstDate.getHours())}-${pad(firstDate.getMinutes())}-${pad(
      firstDate.getSeconds(),
    )}`;
    const startedAt = parseRoundStartMs(roundName) as number;
    expect(startedAt).toBeGreaterThan(0);

    const tempRoot = fs.mkdtempSync(path.join(os.tmpdir(), "gda-harness-coverage-"));
    tempDirs.push(tempRoot);
    const roundDir = path.join(tempRoot, roundName);
    fs.mkdirSync(roundDir, { recursive: true });
    fs.writeFileSync(path.join(roundDir, "evidence.md"), "| case | evidence |\n| --- | --- |\n| U1 | img/u1.png |\n", "utf8");

    const logs: string[] = [];
    const writeSpy = spyOn(process.stdout, "write").mockImplementation((chunk: unknown) => {
      logs.push(String(chunk));
      return true;
    });
    let code = 1;
    try {
      code = runHarnessCoverage(
        { round: roundDir, trace: null, json: false },
        { cliRecords: snapshotRecords, catalog: snapshotCatalog },
      );
    } finally {
      writeSpy.mockRestore();
    }
    expect(code).toBe(0);
    expect(logs.join("\n")).toContain("used=");
    const coverage = JSON.parse(fs.readFileSync(path.join(roundDir, "coverage.json"), "utf8"));
    const explicit = computeCoverage(
      parseTraceJsonl(text),
      snapshotCatalog,
      coverage.evidence_rows,
      startedAt,
    );
    console.log(`[B1-EVIDENCE] default_used=${coverage.coverage_used} explicit_used=${explicit.coverage_used} suspected_gaming=${coverage.suspected_gaming}`);
    expect(coverage.coverage_used).toBe(explicit.coverage_used);
    expect(coverage.coverage_used).toBeGreaterThan(0);
    expect(coverage.suspected_gaming).toBe(false);
    expect(explicit.suspected_gaming).toBe(false);
  });
});
