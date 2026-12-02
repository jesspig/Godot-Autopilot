import path from "node:path";

import {
  ROOT,
  decodeUtf8Strict,
  isDirectory,
  readBytes,
  relOf,
  toPosix,
  walkFiles,
} from "./guard_support";

const SRC = path.join(ROOT, "src");
const INCLUDE = /^\s*#\s*include\s*["<]([^">]+)[">]/;

type Rule = {
  id: string;
  area: string;
  forbidden: RegExp;
  allow: ReadonlyMap<string, string>;
};

const RULES: readonly Rule[] = [
  {
    id: "core-not-tools",
    area: "src/core/",
    forbidden: /(?:^|\/)tools\//,
    allow: new Map<string, string>(),
  },
  {
    id: "base-not-domains",
    area: "src/tools/base/",
    forbidden: /(?:^|\/)tools\/domains\//,
    allow: new Map<string, string>([
      ["src/tools/base/register_all.cpp", "注册根统一汇总各域工具描述，唯一允许引用域头文件的编译单元"],
    ]),
  },
];

type Violation = [string, number, string, string];

function readSource(file: string): string | null {
  try {
    return decodeUtf8Strict(readBytes(file));
  } catch {
    return null;
  }
}

function scanSource(rel: string, text: string): Violation[] {
  const violations: Violation[] = [];
  const lines = text.split(/\r?\n/);
  for (const rule of RULES) {
    if (!rel.startsWith(rule.area)) continue;
    const reason = rule.allow.get(rel);
    if (reason !== undefined) continue;
    lines.forEach((line, index) => {
      const match = INCLUDE.exec(line);
      if (match === null || !rule.forbidden.test(toPosix(match[1]))) return;
      violations.push([rule.id, rel, index + 1, match[1]]);
    });
  }
  return violations;
}

function scanAll(): Violation[] {
  if (!isDirectory(SRC)) return [];
  const violations: Violation[] = [];
  for (const file of walkFiles(SRC)) {
    if (!file.endsWith(".cpp") && !file.endsWith(".hpp")) continue;
    const rel = relOf(file);
    const text = readSource(file);
    if (text === null) continue;
    violations.push(...scanSource(rel, text));
  }
  return violations;
}

function runSelfTests(): number {
  const fixtures: ReadonlyArray<readonly [string, string, number]> = [
    ["src/core/server_context.cpp", '#include "tools/base/dispatch.hpp"', 1],
    ["src/core/control/gcp_tool_arguments.hpp", '#include <tools/base/tool_spec.hpp>', 1],
    ["src/tools/base/dispatch.cpp", '#include "tools/domains/os/os_ops.hpp"', 1],
    ["src/tools/base/register_all.cpp", '#include "tools/domains/os/os_tools.hpp"', 0],
    ["src/tools/domains/os/os_ops.cpp", '#include "tools/base/dispatch.hpp"', 0],
    ["src/core/server_context.cpp", 'const char* text = "tools/base/dispatch.hpp";', 0],
  ];
  for (const [rel, line, expected] of fixtures) {
    const hits = scanSource(rel, line).length;
    if (hits !== expected) {
      console.error(`self-test FAIL: ${rel} 期望 ${expected} 命中，实际 ${hits}: ${line}`);
      return 1;
    }
  }
  console.log("layering-guard self-test OK");
  return 0;
}

function main(): number {
  const args = process.argv.slice(2);
  if (args.length === 1 && args[0] === "--self-test") return runSelfTests();
  const violations = scanAll();
  if (violations.length > 0) {
    for (const [rule, rel, line, include] of violations) {
      console.log(`${rule}: ${rel}:${line}: ${include}`);
    }
    return 1;
  }
  console.log("layering-guard OK");
  return 0;
}

process.exitCode = main();
