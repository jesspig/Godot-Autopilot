import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import {
  ROOT,
  decodeUtf8Strict,
  escapeRegExp,
  readBytes,
  relOf,
  walkFiles,
} from "./guard_support";

type Violation = {
  file: string;
  line: number;
  rule: string;
  message: string;
};

type Baseline = {
  aliasCount: number;
  catalogTotal: number;
  metaTotal: number;
  catalogRowCount: number;
  matrixRowCount: number;
  rowsLength: number;
};

type ScanResult = {
  violations: Violation[];
  references: number;
  releaseLinks: number;
  baseline: Baseline;
  srcCppCount: number;
};

const PATH_ROOTS = [
  "src", "tests", "cli", "cmake", "scripts", "assets", "devtools", "examples",
  "evidence", "skills", "third_party", "tools", "csharp_bridge",
  ".agents", ".handoff", ".github", "bin",
];

const EXPECTED = {
  aliasCount: 317,
  catalogRowCount: 566,
  matrixRowCount: 562,
  srcCppCount: 111,
  catalogTotal: 251,
  metaTotal: 3,
  skillFileCount: 24,
} as const;
const HISTORICAL_REFERENCES: Array<{ path: string; reason: string }> = [
  { path: ".handoff/evidence/T-01/callpath-finding.md", reason: "历史证据页引用" },
  { path: ".handoff/evidence/T-02/mapping.md", reason: "历史证据页引用" },
  { path: ".handoff/evidence/T-03/verdict.md", reason: "历史证据页引用" },
  { path: ".handoff/evidence/T-04/mapping-12-16-17-39.md", reason: "历史证据页引用" },
  { path: ".handoff/evidence/T-08/manifest.md", reason: "历史证据页引用" },
  { path: ".handoff/library/HARNESS_LIBRARY.md", reason: "历史交接资产引用" },
  { path: "assets/HARNESS_LIBRARY.md", reason: "历史交接资产引用" },
  { path: "assets/fixed-task-brief.md", reason: "历史交接资产引用" },
  { path: "cli/src/commands/serve.ts", reason: "已删除的 serve 命令" },
  { path: "evidence/T-03/search-baseline.json", reason: "历史证据页引用" },
  { path: "examples/INDEX.md", reason: "历史示例索引引用" },
  { path: "examples/e2e/jam.json", reason: "按需生成的示例产物" },
  { path: "scripts/cmake_ops.py", reason: "已删除的 Python 构建脚本" },
  { path: "scripts/test_package_integrity.py", reason: "已删除的 Python 脚本" },
  { path: "skills/godot-autopilot-runtime/references/debug-paths.md", reason: "已删除的技能书页面" },
  { path: "tests/config/26_user_tools_code_mode.json", reason: "已删除的 L2 用例配置" },
  { path: "tests/guard/main_thread_guard.py", reason: "已迁移到 TypeScript 的旧守卫" },
  { path: "tests/integration/mcp_test_client.cpp", reason: "已删除的 MCP 测试客户端" },
  { path: "tests/probe/mcp_transport_probe.cpp", reason: "已迁移的传输探针源路径" },
  { path: "tests/scripts/test_cli_contract.py", reason: "已删除的 Python CLI 契约脚本" },
  { path: "tests/unit/mcp_image_content_test.cpp", reason: "已删除的 MCP 图片单测" },
  { path: "tests/unit/skill_resources_test.cpp", reason: "已删除的技能资源单测" },
  { path: "tools/embed_skills.py", reason: "已删除的 Python 技能嵌入脚本" },
  { path: "tools/tool_decl.hpp", reason: "已迁移的工具声明头旧路径" },
  { path: "src/args.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/commands/restart.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/commands/start.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/commands/stop-diagnosis.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/commands/stop.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/core/transport/mcp_http_shim.cpp", reason: "已删除的 HTTP 传输垫片" },
  { path: "src/errors.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/ipc/client.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/main.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/output.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/payload.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/platform.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/preflight.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/probe.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/process.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/registry.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/rpc/client.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/target.ts", reason: "cli.md 中以 cli/ 为根的简写路径" },
  { path: "src/tools/base/authorization.hpp", reason: "已删除的授权门头文件" },
  { path: "src/util/mcp_image_content.hpp", reason: "已删除的 MCP 图片工具头" },
];

const HISTORICAL_SET = new Set(HISTORICAL_REFERENCES.map((entry) => entry.path));
const EXCLUDED_PREFIXES = [
  "docs/wiki/changelog/",
  "docs/wiki/release-notes/",
  "docs/wiki/evidence/",
];
const PATH_TOKEN = new RegExp(`^(?:${PATH_ROOTS.map(escapeRegExp).join("|")})/[A-Za-z0-9_.#/\\-]+$`);
const FILE_TOKEN = /\.[A-Za-z0-9]{1,6}$/;

function readUtf8(file: string): string {
  return decodeUtf8Strict(readBytes(file));
}

function readJson(file: string): Record<string, unknown> {
  const parsed: unknown = JSON.parse(readUtf8(file));
  if (parsed === null || typeof parsed !== "object" || Array.isArray(parsed)) {
    throw new Error(`${relOf(file)} must contain a JSON object`);
  }
  return parsed as Record<string, unknown>;
}

function numberField(record: Record<string, unknown>, key: string, file: string): number {
  const value = record[key];
  if (typeof value !== "number" || !Number.isInteger(value) || value < 0) {
    throw new Error(`${relOf(file)}: ${key} must be a non-negative integer`);
  }
  return value;
}

function collectBaseline(root: string): Baseline {
  const catalogFile = path.join(root, "tests", "data", "tool_catalog_baseline.json");
  const matrixFile = path.join(root, "tests", "data", "capability_matrix.json");
  const catalog = readJson(catalogFile);
  const matrix = readJson(matrixFile);
  const rows = matrix.rows;
  return {
    aliasCount: numberField(catalog, "alias_count", catalogFile),
    catalogTotal: numberField(catalog, "catalog_total", catalogFile),
    metaTotal: numberField(catalog, "meta_total", catalogFile),
    catalogRowCount: numberField(matrix, "catalog_row_count", matrixFile),
    matrixRowCount: numberField(matrix, "row_count", matrixFile),
    rowsLength: Array.isArray(rows) ? rows.length : -1,
  };
}
function candidatePaths(content: string): Array<{ token: string; line: number }> {
  const found: Array<{ token: string; line: number }> = [];
  const patterns = [
    /\[[^\]\n]*\]\(([^)\s]+)\)/g,
    /`([^`\n]+)`/g,
  ];
  for (const pattern of patterns) {
    let match: RegExpExecArray | null;
    while ((match = pattern.exec(content)) !== null) {
      const parts = match[1].split(/\s+/);
      for (const raw of parts) {
        const token = raw.replace(/^[\(\[]+/, "").replace(/[.,;:)\]]+$/, "").replace(/#.*$/, "");
        if (!PATH_TOKEN.test(token) || !FILE_TOKEN.test(token)) continue;
        if (token.includes("...") || token.includes("\\")) continue;
        const line = content.slice(0, match.index).split("\n").length;
        found.push({ token, line });
      }
    }
  }
  return found;
}

function checkReferences(root: string, violations: Violation[]): number {
  const directories = [path.join(root, "docs", "wiki"), path.join(root, ".agents", "skills")];
  let count = 0;
  for (const dir of directories) {
    if (!fs.existsSync(dir) || !fs.statSync(dir).isDirectory()) continue;
    for (const file of walkFiles(dir)) {
      if (!file.endsWith(".md")) continue;
      const relative = path.relative(root, file).split(path.sep).join("/");
      if (EXCLUDED_PREFIXES.some((prefix) => relative.startsWith(prefix)) || relative === "docs/wiki/log.md") continue;
      const content = readUtf8(file);
      for (const candidate of candidatePaths(content)) {
        count += 1;
        if (HISTORICAL_SET.has(candidate.token)) continue;
        if (fs.existsSync(path.join(root, candidate.token))) continue;
        violations.push({
          file: relative,
          line: candidate.line,
          rule: "missing-path",
          message: `引用了不存在的仓库路径 ${candidate.token}`,
        });
      }
    }
  }
  return count;
}

const README_SPECS: ReadmeSpec[] = [
  {
    file: "README.md",
    toolCount: /\*\*(\d+) tools\*\*/,
    metaTools: /(\d+) meta tools/,
    aliases: /(\d+) deprecated tool-name aliases/,
    skillFiles: /(\d+) Markdown files/,
  },
  {
    file: "README.zh-CN.md",
    toolCount: /\*\*(\d+) 个工具\*\*/,
    metaTools: /(\d+) 个元工具/,
    aliases: /(\d+) 条旧工具名别名/,
    skillFiles: /(\d+) 篇 Markdown/,
  },
  {
    file: "README.zh-TW.md",
    toolCount: /\*\*(\d+) 個工具\*\*/,
    metaTools: /(\d+) 個元工具/,
    aliases: /(\d+) 條舊工具名別名/,
    skillFiles: /(\d+) 篇 Markdown/,
  },
  {
    file: "README.ja.md",
    toolCount: /\*\*(\d+) 個のツール\*\*/,
    metaTools: /(\d+) 個のメタツール/,
    aliases: /(\d+) 個の旧ツール名エイリアス/,
    skillFiles: /Markdown (\d+) 篇/,
  },
  {
    file: "README.ko.md",
    toolCount: /\*\*(\d+)개의 도구\*\*/,
    metaTools: /메타 도구 (\d+)개/,
    aliases: /(\d+)개의 이전 도구 이름 별칭/,
    skillFiles: /Markdown (\d+)편/,
  },
];

function checkReleaseNoteLinks(root: string, violations: Violation[]): number {
  const dir = path.join(root, "docs", "release-notes");
  if (!fs.existsSync(dir) || !fs.statSync(dir).isDirectory()) return 0;
  let count = 0;
  for (const file of walkFiles(dir)) {
    if (!file.endsWith(".md")) continue;
    const relative = path.relative(root, file).split(path.sep).join("/");
    const lines = readUtf8(file).split("\n");
    for (let index = 0; index < lines.length; index += 1) {
      for (const match of lines[index].matchAll(/\[[^\]\n]*\]\(([^)\s]+)\)/g)) {
        const target = match[1];
        if (/^(?:[a-z][a-z0-9+.-]*:|#)/i.test(target)) continue;
        count += 1;
        const clean = target.replace(/#.*$/, "");
        if (clean === "") continue;
        if (!fs.existsSync(path.resolve(path.dirname(file), clean))) {
          violations.push({
            file: relative,
            line: index + 1,
            rule: "missing-relative-link",
            message: `相对链接目标不存在 ${target}`,
          });
        }
      }
    }
  }
  return count;
}

type ReadmeSpec = {
  file: string;
  toolCount: RegExp;
  metaTools: RegExp;
  aliases: RegExp;
  skillFiles: RegExp;
};

function checkReadmeNumbers(root: string, violations: Violation[]): void {
  const catalogFile = path.join(root, "tests", "data", "tool_catalog_baseline.json");
  const skillsFile = path.join(root, "cli", "assets", "skills.json");
  if (!fs.existsSync(catalogFile) || !fs.existsSync(skillsFile)) return;
  const catalog = readJson(catalogFile);
  const skills = readJson(skillsFile);
  const catalogTotal = numberField(catalog, "catalog_total", catalogFile);
  const metaTotal = numberField(catalog, "meta_total", catalogFile);
  const aliasCount = numberField(catalog, "alias_count", catalogFile);
  const skillFileCount = numberField(skills, "file_count", skillsFile);
  for (const spec of README_SPECS) {
    const file = path.join(root, spec.file);
    if (!fs.existsSync(file)) continue;
    const content = readUtf8(file);
    const checks: Array<[string, RegExp, number, string]> = [
      ["徽章工具数", /tools-(\d+)-brightgreen/, catalogTotal, "tool_catalog_baseline.json 的 catalog_total"],
      ["正文工具数", spec.toolCount, catalogTotal, "catalog_total"],
      ["元工具数", spec.metaTools, metaTotal, "meta_total"],
      ["生产别名数", spec.aliases, aliasCount, "alias_count"],
      ["技能书文件数", spec.skillFiles, skillFileCount, "skills.json 的 file_count"],
    ];
    for (const [label, pattern, value, source] of checks) {
      const match = pattern.exec(content);
      if (match === null) {
        violations.push({ file: spec.file, line: 1, rule: "readme-drift", message: `README 缺少可核对的${label}（期望 ${value}，来源 ${source}）` });
        continue;
      }
      const actual = Number(match[1]);
      if (actual !== value) {
        const line = content.slice(0, match.index).split("\n").length;
        violations.push({ file: spec.file, line, rule: "readme-drift", message: `README ${label}=${actual}，期望 ${value}（来源 ${source}）` });
      }
    }
  }
}

type ToolRecord = { name: string; domain: string; side_effect: string };
type ToolPageRow = { domain: string; declared: number; tools: Array<{ name: string; effect?: string; aliases: string[] }> };

function parseToolPage(text: string): { rows: ToolPageRow[]; headingTotal?: { domains: number; tools: number } } {
  const lines = text.split("\n");
  const rows: ToolPageRow[] = [];
  let current: ToolPageRow | null = null;
  let cols: string[] | null = null;
  let headingTotal: { domains: number; tools: number } | undefined;
  for (const line of lines) {
    if (headingTotal === undefined && /^# /.test(line)) {
      const match = line.match(/(\d+) 域 (\d+) 工具/);
      if (match !== null) headingTotal = { domains: Number(match[1]), tools: Number(match[2]) };
      continue;
    }
    const heading = line.match(/^## (.+?)（(\d+)[^）]*）\s*$/);
    if (heading !== null) {
      current = { domain: heading[1].trim(), declared: Number(heading[2]), tools: [] };
      rows.push(current);
      cols = null;
      continue;
    }
    if (/^## /.test(line)) {
      current = null;
      cols = null;
      continue;
    }
    if (current === null) continue;
    if (/^\|\s*工具\s*\|/.test(line)) {
      cols = line.split("|").map((cell) => cell.trim());
      continue;
    }
    if (cols === null || !/^\|/.test(line) || /^\|\s*[-: ]+\|/.test(line)) continue;
    const cells = line.split("|").map((cell) => cell.trim());
    const toolCell = cells[cols.indexOf("工具")] ?? "";
    const names = [...toolCell.matchAll(/`([a-z0-9_]+)`/g)].map((match) => match[1]);
    if (names.length === 0) continue;
    const effectIndex = cols.indexOf("副作用");
    const effectCell = effectIndex >= 0 ? (cells[effectIndex] ?? "").trim() : "";
    const parts = effectCell.split("/").map((part) => part.trim()).filter((part) => part !== "");
    const aliasIndex = cols.findIndex((cell) => cell.includes("旧名") || cell.includes("别名"));
    const aliasCell = aliasIndex > 0 ? (cells[aliasIndex] ?? "") : "";
    const aliases = [...aliasCell.matchAll(/`([a-z0-9_]+)`/g)].map((match) => match[1]);
    names.forEach((name, index) => {
      const effect = effectIndex < 0 ? undefined : parts.length === names.length ? parts[index] : parts.length === 1 ? parts[0] : undefined;
      current!.tools.push({ name, effect, aliases });
    });
  }
  return { rows, headingTotal };
}

function checkToolPages(root: string, violations: Violation[]): void {
  const baselineFile = path.join(root, "tests", "data", "tool_catalog_baseline.json");
  const matrixFile = path.join(root, "tests", "data", "capability_matrix.json");
  if (!fs.existsSync(baselineFile) || !fs.existsSync(matrixFile)) return;
  const baseline = readJson(baselineFile);
  const toolList = baseline.tools;
  const rawByDomain = baseline.by_domain;
  if (!Array.isArray(toolList) || rawByDomain === null || typeof rawByDomain !== "object") return;
  const tools = toolList as ToolRecord[];
  const byDomain = rawByDomain as Record<string, number>;
  const aliasMappings = Array.isArray(baseline.alias_mappings) ? (baseline.alias_mappings as Array<{ name: string; canonical: string }>) : [];
  const aliasToCanon = new Map(aliasMappings.map((mapping) => [mapping.name, mapping.canonical]));
  const baselineNames = new Set(tools.map((tool) => tool.name));
  const domainTotal = typeof baseline.domain_total === "number" ? baseline.domain_total : tools.length;
  const expectedDomains = Object.keys(byDomain).sort();
  for (const page of ["docs/wiki/modules/tools_ops_a.md", "docs/wiki/modules/tools_ops_b.md"]) {
    const file = path.join(root, page);
    if (!fs.existsSync(file)) continue;
    const parsed = parseToolPage(readUtf8(file));
    const covered: string[] = [];
    let listedTotal = 0;
    const declaredTotal = parsed.rows.reduce((sum, row) => sum + row.declared, 0);
    for (const row of parsed.rows) {
      covered.push(row.domain);
      const expected = byDomain[row.domain];
      if (expected === undefined) {
        violations.push({ file: page, line: 1, rule: "tool-page-drift", message: `未知域 ${row.domain}（不在基线 by_domain 内）` });
        continue;
      }
      if (row.declared !== expected) {
        violations.push({ file: page, line: 1, rule: "tool-page-drift", message: `${row.domain}: 标题声明 ${row.declared}，基线 ${expected}` });
      }
      const expectedTools = new Map(tools.filter((tool) => tool.domain === row.domain).map((tool) => [tool.name, tool]));
      const listed = new Set(row.tools.map((tool) => tool.name));
      listedTotal += listed.size;
      for (const name of expectedTools.keys()) {
        if (!listed.has(name)) violations.push({ file: page, line: 1, rule: "tool-page-drift", message: `${row.domain}: 漏列 ${name}` });
      }
      for (const entry of row.tools) {
        const tool = expectedTools.get(entry.name);
        if (tool === undefined) {
          violations.push({ file: page, line: 1, rule: "tool-page-drift", message: `${row.domain}: 基线无此工具 ${entry.name}` });
          continue;
        }
        if (entry.effect !== undefined && entry.effect !== tool.side_effect) {
          violations.push({ file: page, line: 1, rule: "tool-page-drift", message: `${entry.name}: 表内副作用[${entry.effect}]，基线 ${tool.side_effect}` });
        }
        for (const alias of entry.aliases) {
          const canonical = aliasToCanon.get(alias);
          if (canonical === undefined) {
            violations.push({ file: page, line: 1, rule: "tool-page-drift", message: `${entry.name}: 别名 ${alias} 不在基线 alias_mappings` });
          } else if (baselineNames.has(canonical) && canonical !== entry.name) {
            violations.push({ file: page, line: 1, rule: "tool-page-drift", message: `${entry.name}: 别名 ${alias} 实指 ${canonical}` });
          }
        }
      }
    }
    if (parsed.headingTotal !== undefined) {
      if (parsed.headingTotal.domains !== covered.length || parsed.headingTotal.tools !== listedTotal) {
        violations.push({ file: page, line: 1, rule: "tool-page-drift", message: `标题合计 ${parsed.headingTotal.domains} 域 ${parsed.headingTotal.tools} 工具，表内 ${covered.length} 域 ${listedTotal} 工具` });
      }
    }
    if (declaredTotal !== listedTotal) {
      violations.push({ file: page, line: 1, rule: "tool-page-drift", message: `分节声明合计 ${declaredTotal}，表内实际 ${listedTotal}` });
    }
    const duplicated = covered.filter((domain, index) => covered.indexOf(domain) !== index);
    if (duplicated.length > 0) violations.push({ file: page, line: 1, rule: "tool-page-drift", message: `重复域 ${[...new Set(duplicated)].join(",")}` });
  }
  const allPages = ["docs/wiki/modules/tools_ops_a.md", "docs/wiki/modules/tools_ops_b.md"]
    .map((page) => path.join(root, page))
    .filter((file) => fs.existsSync(file));
  if (allPages.length === 2) {
    const covered: string[] = [];
    for (const file of allPages) {
      for (const row of parseToolPage(readUtf8(file)).rows) covered.push(row.domain);
    }
    const missing = expectedDomains.filter((domain) => !covered.includes(domain));
    if (missing.length > 0) violations.push({ file: "docs/wiki/modules", line: 1, rule: "tool-page-drift", message: `A/B 两组未覆盖域 ${missing.join(",")}` });
    const listed = new Set(covered);
    const extra = covered.filter((domain) => byDomain[domain] === undefined);
    if (extra.length > 0) violations.push({ file: "docs/wiki/modules", line: 1, rule: "tool-page-drift", message: `不在基线的域 ${[...new Set(extra)].join(",")}` });
    if (listed.size !== expectedDomains.length || covered.length !== expectedDomains.length) {
      violations.push({ file: "docs/wiki/modules", line: 1, rule: "tool-page-drift", message: `域覆盖数 ${covered.length}（去重 ${listed.size}），基线 ${expectedDomains.length}（域工具 ${domainTotal}）` });
    }
  }
}

function tableRows(content: string): Array<{ label: string; value: string; line: number }> {
  const rows: Array<{ label: string; value: string; line: number }> = [];
  const lines = content.split("\n");
  const start = lines.findIndex((line) => /^\|\s*条目\s*\|\s*当前数值/.test(line));
  if (start < 0) return rows;
  for (let i = start; i < lines.length; i += 1) {
    const line = lines[i];
    if (i > start && /^##\s/.test(line)) break;
    if (!/^\s*\|/.test(line)) continue;
    const cells = line.split("|").map((cell) => cell.trim());
    if (cells.length < 4) continue;
    rows.push({ label: cells[1], value: cells[2], line: i + 1 });
  }
  return rows;
}

function expectNumber(value: string, pattern: RegExp, label: string, expected: number, actual: number, file: string, line: number, violations: Violation[]): void {
  const match = pattern.exec(value);
  if (match === null) {
    violations.push({ file, line, rule: "numeric-drift", message: `数值核算总表「${label}」缺少可核对的数字` });
    return;
  }
  const documentValue = Number(match[1]);
  if (documentValue !== expected || documentValue !== actual) {
    violations.push({
      file,
      line,
      rule: "numeric-drift",
      message: `数值核算总表「${label}」=${documentValue}，基线/磁盘=${actual}，期望=${expected}`,
    });
  }
}

function checkNumbers(root: string, violations: Violation[]): { baseline: Baseline; srcCppCount: number } {
  const wiki = path.join(root, "docs", "wiki", "tests.md");
  const content = readUtf8(wiki);
  const baseline = collectBaseline(root);
  const srcCppCount = walkFiles(path.join(root, "src")).filter((file) => file.endsWith(".cpp")).length;
  const rows = tableRows(content);
  const wikiFile = relOf(wiki);
  const alias = rows.find((row) => row.label.includes("生产别名"));
  const matrix = rows.find((row) => row.label.includes("能力矩阵"));
  const sources = rows.find((row) => row.label.includes("add_library 源文件"));
  if (alias === undefined || matrix === undefined || sources === undefined) {
    violations.push({ file: wikiFile, line: 1, rule: "numeric-drift", message: "数值核算总表缺少生产别名/能力矩阵/add_library 源文件三行" });
    return { baseline, srcCppCount };
  }
  expectNumber(alias.value, /^(\d+)/, "生产别名", EXPECTED.aliasCount, baseline.aliasCount, wikiFile, alias.line, violations);
  expectNumber(matrix.value, /(\d+)\s*catalog\s*行/, "能力矩阵 catalog 行", EXPECTED.catalogRowCount, baseline.catalogRowCount, wikiFile, matrix.line, violations);
  expectNumber(matrix.value, /(\d+)\s*域行/, "能力矩阵域行", EXPECTED.matrixRowCount, baseline.matrixRowCount, wikiFile, matrix.line, violations);
  expectNumber(sources.value, /^(\d+)/, "add_library 源文件", EXPECTED.srcCppCount, srcCppCount, wikiFile, sources.line, violations);
  if (baseline.rowsLength !== baseline.matrixRowCount) {
    violations.push({ file: "tests/data/capability_matrix.json", line: 1, rule: "numeric-drift", message: `rows 长度 ${baseline.rowsLength} 与 row_count ${baseline.matrixRowCount} 不一致` });
  }
  if (baseline.aliasCount !== EXPECTED.aliasCount || baseline.catalogRowCount !== EXPECTED.catalogRowCount) {
    violations.push({ file: "tests/data", line: 1, rule: "numeric-drift", message: `基线 JSON 数值漂移：alias_count=${baseline.aliasCount}, catalog_row_count=${baseline.catalogRowCount}` });
  }
  return { baseline, srcCppCount };
}

function scan(root: string): ScanResult {
  const violations: Violation[] = [];
  const references = checkReferences(root, violations);
  const releaseLinks = checkReleaseNoteLinks(root, violations);
  checkReadmeNumbers(root, violations);
  checkToolPages(root, violations);
  const numeric = checkNumbers(root, violations);
  return { violations, references, releaseLinks, ...numeric };
}

function report(result: ScanResult): number {
  result.violations.sort((a, b) => `${a.file}:${a.line}:${a.rule}`.localeCompare(`${b.file}:${b.line}:${b.rule}`));
  for (const violation of result.violations) {
    process.stderr.write(`${violation.file}:${violation.line}: [${violation.rule}] ${violation.message}\n`);
  }
  if (result.violations.length > 0) {
    process.stderr.write(`wiki-guard FAILED with ${result.violations.length} violation(s)\n`);
    return 1;
  }
  process.stdout.write(`wiki-guard OK (${result.references} path references, ${result.releaseLinks} release-note links, alias=${result.baseline.aliasCount}, catalog=${result.baseline.catalogTotal}, catalog_rows=${result.baseline.catalogRowCount}, src_cpp=${result.srcCppCount})\n`);
  return 0;
}
type Fixture = {
  wikiPages?: Record<string, string>;
  skills?: Record<string, string>;
  readmes?: Record<string, string>;
  releaseNotes?: Record<string, string>;
  toolPages?: Record<string, string>;
  toolBaseline?: Record<string, unknown>;
  catalogTotal?: number;
  metaTotal?: number;
  skillFileCount?: number;
  aliasCount?: number;
  wikiAliasCount?: number;
  catalogRowCount?: number;
  wikiCatalogRowCount?: number;
  matrixRowCount?: number;
  srcCppCount?: number;
  wikiSrcCppCount?: number;
  omitWiki?: boolean;
};

function writeFixture(root: string, fixture: Fixture): void {
  const write = (relative: string, content: string): void => {
    const target = path.join(root, relative);
    fs.mkdirSync(path.dirname(target), { recursive: true });
    fs.writeFileSync(target, content, "utf8");
  };
  const aliasValue = fixture.aliasCount ?? EXPECTED.aliasCount;
  const catalogValue = fixture.catalogRowCount ?? EXPECTED.catalogRowCount;
  const matrixValue = fixture.matrixRowCount ?? EXPECTED.matrixRowCount;
  const srcValue = fixture.srcCppCount ?? EXPECTED.srcCppCount;
  const wikiAliasValue = fixture.wikiAliasCount ?? aliasValue;
  const wikiCatalogValue = fixture.wikiCatalogRowCount ?? catalogValue;
  const wikiSrcValue = fixture.wikiSrcCppCount ?? srcValue;
  const tick = String.fromCharCode(96);
  const table = [
    "# 数值核算总表",
    "",
    "| 条目 | 当前数值 | 复算命令 | 结论 |",
    "| --- | --- | --- | --- |",
    `| 生产别名 | ${wikiAliasValue}（说明） | 命令 | 一致 |`,
    `| 能力矩阵 | ${matrixValue} 域行 / ${wikiCatalogValue} catalog 行；mapped 315 / kept 253 / missing 0 | 命令 | 一致 |`,
    `| add_library 源文件 | ${wikiSrcValue} 个 ${tick}.cpp${tick} | 命令 | 一致 |`,
  ].join("\n");
  if (!fixture.omitWiki) write("docs/wiki/tests.md", table);
  for (const [relative, content] of Object.entries(fixture.wikiPages ?? {})) write(`docs/wiki/${relative}`, content);
  for (const [relative, content] of Object.entries(fixture.skills ?? {})) write(`.agents/skills/${relative}`, content);
  for (const [relative, content] of Object.entries(fixture.readmes ?? {})) write(relative, content);
  for (const [relative, content] of Object.entries(fixture.releaseNotes ?? {})) write(`docs/release-notes/${relative}`, content);
  for (const [relative, content] of Object.entries(fixture.toolPages ?? {})) write(`docs/wiki/modules/${relative}`, content);
  const defaultBaseline = { alias_count: aliasValue, catalog_total: fixture.catalogTotal ?? EXPECTED.catalogTotal, meta_total: fixture.metaTotal ?? EXPECTED.metaTotal };
  write("tests/data/tool_catalog_baseline.json", JSON.stringify(fixture.toolBaseline === undefined ? defaultBaseline : { ...defaultBaseline, ...fixture.toolBaseline }));
  write("cli/assets/skills.json", JSON.stringify({ file_count: fixture.skillFileCount ?? EXPECTED.skillFileCount }));
  write("tests/data/capability_matrix.json", JSON.stringify({ row_count: matrixValue, catalog_row_count: catalogValue, rows: new Array(matrixValue).fill({}) }));
  for (let i = 0; i < srcValue; i += 1) write(`src/probe_${i}.cpp`, "");
}

type Case = {
  name: string;
  fixture: Fixture;
  expected: string[];
};

function selfTest(): number {
  const cases: Case[] = [
    { name: "clean", fixture: {}, expected: [] },
    {
      name: "wiki missing path",
      fixture: { wikiPages: { "page.md": `见 ${String.fromCharCode(96)}src/core/wiki_guard_absent_probe.cpp${String.fromCharCode(96)}` } },
      expected: ["missing-path"],
    },
    {
      name: "skill missing path",
      fixture: { skills: { "demo/SKILL.md": `见 ${String.fromCharCode(96)}tests/guard/wiki_guard_absent_probe.ts${String.fromCharCode(96)}` } },
      expected: ["missing-path"],
    },
    { name: "document alias drift", fixture: { wikiAliasCount: EXPECTED.aliasCount - 1 }, expected: ["numeric-drift"] },
    { name: "baseline alias drift", fixture: { aliasCount: EXPECTED.aliasCount + 1 }, expected: ["numeric-drift"] },
    { name: "document catalog drift", fixture: { wikiCatalogRowCount: EXPECTED.catalogRowCount - 1 }, expected: ["numeric-drift"] },
    { name: "baseline catalog drift", fixture: { catalogRowCount: EXPECTED.catalogRowCount + 1 }, expected: ["numeric-drift"] },
    { name: "document src count drift", fixture: { wikiSrcCppCount: EXPECTED.srcCppCount - 1 }, expected: ["numeric-drift"] },
    { name: "disk src count drift", fixture: { srcCppCount: EXPECTED.srcCppCount + 1, wikiSrcCppCount: EXPECTED.srcCppCount }, expected: ["numeric-drift"] },
    {
      name: "historical whitelist",
      fixture: { wikiPages: { "history.md": `旧路径 ${String.fromCharCode(96)}tests/probe/mcp_transport_probe.cpp${String.fromCharCode(96)}` } },
      expected: [],
    },
    {
      name: "excluded changelog page",
      fixture: { wikiPages: { "changelog/old.md": `旧路径 ${String.fromCharCode(96)}src/absent_old.cpp${String.fromCharCode(96)}` } },
      expected: [],
    },
    {
      name: "glob and placeholder ignored",
      fixture: { wikiPages: { "globs.md": `${String.fromCharCode(96)}src/*/missing.cpp${String.fromCharCode(96)} ${String.fromCharCode(96)}tests/<name>_test.cpp${String.fromCharCode(96)}` } },
      expected: [],
    },
    {
      name: "release note missing relative link",
      fixture: { releaseNotes: { "broken.md": "[x](../../missing/absent.cpp)" } },
      expected: ["missing-relative-link"],
    },
    {
      name: "release note valid relative link",
      fixture: { releaseNotes: { "ok.md": "[tests](../wiki/tests.md)" } },
      expected: [],
    },
    {
      name: "readme numbers drift",
      fixture: {
        readmes: {
          "README.md": "![Tools](https://img.shields.io/badge/tools-999-brightgreen)\n\n**999 tools** with 9 meta tools, 999 deprecated tool-name aliases and 9 Markdown files.",
        },
      },
      expected: ["readme-drift"],
    },
    {
      name: "readme numbers aligned",
      fixture: {
        readmes: {
          "README.md": `![Tools](https://img.shields.io/badge/tools-${EXPECTED.catalogTotal}-brightgreen)\n\n**${EXPECTED.catalogTotal} tools** with ${EXPECTED.metaTotal} meta tools, ${EXPECTED.aliasCount} deprecated tool-name aliases and ${EXPECTED.skillFileCount} Markdown files.`,
        },
      },
      expected: [],
    },
    {
      name: "tool pages aligned",
      fixture: {
        toolBaseline: {
          domain_total: 3,
          by_domain: { Scene: 2, Debug: 1 },
          tools: [
            { name: "create_scene", domain: "Scene", side_effect: "WritesScene" },
            { name: "get_scene", domain: "Scene", side_effect: "None" },
            { name: "print_debug_log", domain: "Debug", side_effect: "None" },
          ],
          alias_mappings: [],
        },
        toolPages: {
          "tools_ops_a.md":
            "# 领域工具模块（A 组 1 域 2 工具）\n\n## Scene（2）\n\n| 工具 | 说明 | 副作用 | 旧名（别名） |\n|---|---|---|---|\n| `create_scene` | 建场景 | WritesScene | — |\n| `get_scene` | 读场景 | None | — |\n",
          "tools_ops_b.md":
            "# 工具实现模块 B（1 域 1 工具）\n\n## Debug（1）\n\n| 工具 | 说明 | 副作用 | 旧名（别名） |\n|---|---|---|---|\n| `print_debug_log` | 日志 | None | — |\n",
        },
      },
      expected: [],
    },
    {
      name: "tool page side effect drift",
      fixture: {
        toolBaseline: {
          domain_total: 2,
          by_domain: { Scene: 1 },
          tools: [{ name: "create_scene", domain: "Scene", side_effect: "WritesScene" }],
          alias_mappings: [],
        },
        toolPages: {
          "tools_ops_a.md":
            "# 领域工具模块（A 组 1 域 1 工具）\n\n## Scene（1）\n\n| 工具 | 说明 | 副作用 | 旧名（别名） |\n|---|---|---|---|\n| `create_scene` | 建场景 | None | — |\n",
          "tools_ops_b.md": "# 工具实现模块 B（0 域 0 工具）\n",
        },
      },
      expected: ["tool-page-drift"],
    },
    {
      name: "tool page missing domain",
      fixture: {
        toolBaseline: {
          domain_total: 2,
          by_domain: { Scene: 1, Debug: 1 },
          tools: [
            { name: "create_scene", domain: "Scene", side_effect: "WritesScene" },
            { name: "print_debug_log", domain: "Debug", side_effect: "None" },
          ],
          alias_mappings: [],
        },
        toolPages: {
          "tools_ops_a.md":
            "# 领域工具模块（A 组 1 域 1 工具）\n\n## Scene（1）\n\n| 工具 | 说明 | 副作用 | 旧名（别名） |\n|---|---|---|---|\n| `create_scene` | 建场景 | WritesScene | — |\n",
          "tools_ops_b.md": "# 工具实现模块 B（0 域 0 工具）\n",
        },
      },
      expected: ["tool-page-drift"],
    },
  ];
  for (const testCase of cases) {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), "gda-wiki-guard-"));
    try {
      writeFixture(root, testCase.fixture);
      const result = scan(root);
      const actual = [...new Set(result.violations.map((violation) => violation.rule))].sort();
      const expected = [...testCase.expected].sort();
      if (JSON.stringify(actual) !== JSON.stringify(expected)) {
        process.stderr.write(`wiki-guard self-test FAIL ${testCase.name}: ${JSON.stringify(actual)} != ${JSON.stringify(expected)}\n`);
        return 1;
      }
      process.stdout.write(`wiki-guard self-test OK: ${testCase.name}\n`);
    } finally {
      fs.rmSync(root, { recursive: true, force: true });
    }
  }
  process.stdout.write("wiki-guard self-test OK\n");
  return 0;
}

function main(): number {
  const args = process.argv.slice(2);
  if (args.length === 1 && args[0] === "--self-test") return selfTest();
  let root = ROOT;
  if (args.length === 2 && args[0] === "--root") {
    root = path.resolve(args[1]);
  } else if (args.length > 0) {
    process.stderr.write("usage: wiki_guard.ts [--root <dir>] [--self-test]\n");
    return 2;
  }
  if (!fs.existsSync(root) || !fs.statSync(root).isDirectory()) {
    process.stderr.write(`wiki-guard: root is not a directory: ${root}\n`);
    return 2;
  }
  try {
    return report(scan(root));
  } catch (error) {
    process.stderr.write(`wiki-guard: read error: ${error instanceof Error ? error.message : String(error)}\n`);
    return 2;
  }
}

process.exitCode = main();