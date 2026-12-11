import fs from "node:fs";
import path from "node:path";

import { ROOT, relOf, walkFiles } from "./guard_support";

const DOMAINS_DIR = path.join(ROOT, "src", "tools", "domains");
const REGISTER_ALL = path.join(ROOT, "src", "tools", "base", "register_all.cpp");
const LIFECYCLE = path.join(ROOT, "src", "tools", "base", "tool_lifecycle.hpp");
const BASELINE = path.join(ROOT, "tests", "data", "tool_catalog_baseline.json");
const DERIVED_FLAGS = ["kMutating", "kUndoable"];

type BaselineTool = { name: string; side_effect: string; flags: string[] };

function specText(text: string, label: string): string[] {
  const problems: string[] = [];
  const lines = text.split("\n");
  for (let index = 0; index < lines.length; index += 1) {
    if (/ToolSpec\s*(\w+\s*)?\{/.test(lines[index])) {
      problems.push(label + ":" + (index + 1) + ": 禁止 ToolSpec 位置初始化");
    }
  }
  for (const match of text.matchAll(/\.flags\(([^()]*)\)/g)) {
    if (DERIVED_FLAGS.some((flag) => match[1].includes(flag))) {
      const line = text.slice(0, match.index).split("\n").length;
      problems.push(label + ":" + line + ": flags 不得显式声明派生位 kMutating/kUndoable");
    }
  }
  for (const match of text.matchAll(/(?:deprecated_since|removal_version)\s*=\s*"[^"]+"/g)) {
    const line = text.slice(0, match.index).split("\n").length;
    problems.push(label + ":" + line + ": 别名退役不得写死版本字面量");
  }
  return problems;
}

function checkBaseline(): string[] {
  const problems: string[] = [];
  if (!fs.existsSync(BASELINE)) return ["tests/data/tool_catalog_baseline.json 缺失"];
  const data = JSON.parse(fs.readFileSync(BASELINE, "utf8")) as Record<string, unknown>;
  const groups = ["tools", "meta_tools", "system_tools"];
  for (const group of groups) {
    const rows = data[group];
    if (!Array.isArray(rows)) {
      problems.push("基线缺少 " + group + " 数组");
      continue;
    }
    for (const row of rows as BaselineTool[]) {
      if (row.side_effect !== "None") continue;
      const derived = (row.flags ?? []).filter((flag) => DERIVED_FLAGS.includes(flag));
      if (derived.length > 0) {
        problems.push("基线 " + row.name + " side_effect=None 但含 " + derived.join(","));
      }
    }
  }
  return problems;
}

function selfTest(): number {
  const good = "ToolSpec::builder().name(\"x\").side_effect(SideEffect::None).flags(tool_flags::kMeta).build()";
  const badPositional = "ToolSpec spec{\"x\", \"d\", \"C\", {}}";
  const badFlags = "ToolSpec::builder().side_effect(SideEffect::None).flags(tool_flags::kMutating).build()";
  const badVersion = "alias.removal_version = \"9.9.9\"";
  if (specText(good, "self").length !== 0 || specText(badPositional, "self").length !== 1 ||
      specText(badFlags, "self").length !== 1 || specText(badVersion, "self").length !== 1) {
    console.error("tool-metadata-guard self-test FAIL: 判据未按预期触发");
    return 1;
  }
  console.log("tool-metadata-guard self-test OK");
  return 0;
}

function main(): number {
  if (process.argv.slice(2).includes("--self-test")) return selfTest();
  const problems: string[] = [];
  if (!fs.existsSync(LIFECYCLE)) {
    problems.push("tool_lifecycle.hpp 缺失");
  } else {
    const lifecycle = fs.readFileSync(LIFECYCLE, "utf8");
    if (!lifecycle.includes("kDeprecatedSince") || !lifecycle.includes("kRemovalVersion")) {
      problems.push("tool_lifecycle.hpp 缺少集中版本常量");
    }
    if (/k(?:DeprecatedSince|RemovalVersion)\s*=\s*"[^"]+"/.test(lifecycle)) {
      problems.push("tool_lifecycle.hpp 不得设置版本化退役承诺");
    }
  }
  if (!fs.existsSync(DOMAINS_DIR)) {
    problems.push("src/tools/domains 缺失");
  } else {
    for (const file of walkFiles(DOMAINS_DIR)) {
      if (!file.endsWith("_tools.hpp")) continue;
      problems.push(...specText(fs.readFileSync(file, "utf8"), relOf(file)));
    }
  }
  if (fs.existsSync(REGISTER_ALL)) {
    problems.push(...specText(fs.readFileSync(REGISTER_ALL, "utf8"), relOf(REGISTER_ALL)));
  } else {
    problems.push("register_all.cpp 缺失");
  }
  problems.push(...checkBaseline());
  if (problems.length > 0) {
    for (const problem of problems) console.error("tool-metadata-guard: " + problem);
    return 1;
  }
  console.log("tool-metadata-guard OK");
  return 0;
}

process.exitCode = main();
