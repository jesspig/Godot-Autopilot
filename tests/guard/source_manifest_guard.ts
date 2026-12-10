import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import {
  ROOT,
  decodeUtf8Strict,
  escapeRegExp,
  isDirectory,
  readBytes,
  toPosix,
  walkFiles,
} from "./guard_support";

const PLUGIN_MANIFESTS = [
  "gda_core.cmake",
  "api_contract.cmake",
  "api_storage.cmake",
  "api_transport.cmake",
  "api_instance_guard.cmake",
  "cli_foundation.cmake",
];
const L1_MANIFESTS = [
  "gda_unit_sources.cmake",
  "api_unit_contract.cmake",
  "api_unit_storage.cmake",
  "api_unit_transport.cmake",
  "api_unit_instance_guard.cmake",
  "cli_unit_sources.cmake",
];
const MANIFEST_BLOCK_PATTERN = /(?:set|add_executable)\s*\(([^)]*)\)/gs;
const LIBRARY_BLOCK_PATTERN = /add_library\s*\(([^)]*)\)/gs;
const VAR_REF_PATTERN = /\$\{[^}]+\}/;
const COMMENT_PATTERN = /#[^\n]*/g;
const CMAKE_SOURCE_PREFIX = "${CMAKE_SOURCE_DIR}/";
const TEST_OPS_GLOBS = [
  "src/tools/domains/*/*_ops.cpp",
  "src/tools/base/*_ops.cpp",
];
const REVERSE_EXEMPT = new Set([
  "src/core/mode_detector.cpp",
  "src/core/observability/monitor_env.cpp",
  "src/main.cpp",
  "src/runtime/game_bridge.cpp",
  "src/runtime/game_bridge_eval.cpp",
  "src/runtime/game_bridge_input.cpp",
  "src/runtime/game_bridge_verify.cpp",
  "src/tools/base/autopilot_tools.cpp",
  "src/ui/gda_log_dock.cpp",
]);
const OPS_GLOB_BLOCK_PATTERN = /file\s*\(\s*GLOB_RECURSE\s+GDA_TOOLS_OPS_SOURCES([^)]*)\)/s;
const QUOTED_PATTERN = /"([^"]+)"/g;

class ManifestReadError extends Error {}

type ScanResult = {
  productionEntries: Set<string>;
  srcActual: Set<string>;
  l1Entries: Set<string>;
  testEntries: Set<string>;
  testActual: Set<string>;
  globExemptOps: Set<string>;
  reverseExempt: Set<string>;
  errors: string[];
};

type L1FixtureEntry = {
  file: string;
  variable: string;
  sources: string[];
};

type FixtureSpec = {
  production: string[];
  l1?: L1FixtureEntry[];
  files?: string[];
  testFiles?: string[];
  raw?: Record<string, string>;
  omitManifest?: string;
  omitSrc?: boolean;
};

type FixtureCase = {
  name: string;
  spec: FixtureSpec;
  expectedErrors: string[];
  expectedReadError?: string;
};

function parseBlockTokens(file: string, pattern: RegExp): string[] {
  let text: string;
  try {
    text = decodeUtf8Strict(readBytes(file));
  } catch (error) {
    throw new ManifestReadError(
      `source-manifest-guard: read error: ${toPosix(path.relative(ROOT, file))}: ${(error as Error).message}`,
    );
  }
  const tokens: string[] = [];
  const withoutComments = text.replace(COMMENT_PATTERN, "");
  for (const block of withoutComments.matchAll(pattern)) {
    for (const raw of block[1].split(/\s+/)) {
      if (raw === "") continue;
      let token = raw;
      if (
        (token.startsWith('"') && token.endsWith('"')) ||
        (token.startsWith("'") && token.endsWith("'"))
      ) {
        token = token.slice(1, -1);
      }
      if (token.startsWith(CMAKE_SOURCE_PREFIX)) token = token.slice(CMAKE_SOURCE_PREFIX.length);
      if (VAR_REF_PATTERN.test(token)) continue;
      tokens.push(token.replace(/\\/g, "/"));
    }
  }
  return tokens;
}

function parseManifestTokens(file: string): string[] {
  return parseBlockTokens(file, MANIFEST_BLOCK_PATTERN);
}

function relativeSource(root: string, file: string): string {
  return toPosix(path.relative(root, file));
}

function globMatches(value: string, pattern: string): boolean {
  if (pattern.includes("**")) {
    throw new Error(`source-manifest-guard: unsupported glob pattern: ${pattern}`);
  }
  const regex = new RegExp(
    `^${pattern.split("*").map((part) => escapeRegExp(part)).join("[^/]+")}$`,
  );
  return regex.test(value);
}

function scanRoot(root: string): ScanResult {
  const srcRoot = path.join(root, "src");
  if (!isDirectory(srcRoot)) {
    return {
      productionEntries: new Set<string>(),
      srcActual: new Set<string>(),
      l1Entries: new Set<string>(),
      testEntries: new Set<string>(),
      testActual: new Set<string>(),
      globExemptOps: new Set<string>(),
      reverseExempt: new Set<string>(),
      errors: [`src directory is not a directory: ${toPosix(path.relative(root, srcRoot))}`],
    };
  }

  const productionEntries = new Set<string>();
  for (const token of parseBlockTokens(path.join(root, "CMakeLists.txt"), LIBRARY_BLOCK_PATTERN)) {
    if (token.startsWith("src/")) productionEntries.add(token);
  }
  for (const name of PLUGIN_MANIFESTS) {
    for (const token of parseManifestTokens(path.join(root, "cmake", "sources", name))) {
      if (token.startsWith("src/")) productionEntries.add(token);
    }
  }

  const srcActual = new Set(
    walkFiles(srcRoot)
      .filter((file) => file.endsWith(".cpp"))
      .map((file) => relativeSource(root, file)),
  );
  const globExemptOps = new Set(
    [...productionEntries].filter((item) =>
      TEST_OPS_GLOBS.some((pattern) => globMatches(item, pattern)),
    ),
  );
  const reverseExempt = new Set(
    [...productionEntries].filter((item) => REVERSE_EXEMPT.has(item)),
  );

  const errors: string[] = [];
  for (const item of [...srcActual].filter((item) => !productionEntries.has(item)).sort()) {
    errors.push(`production manifests miss: ${item}`);
  }
  for (const item of [...productionEntries].filter((item) => !srcActual.has(item)).sort()) {
    errors.push(`production manifests list non-existent source: ${item}`);
  }

  const l1Entries = new Set<string>();
  for (const name of L1_MANIFESTS) {
    for (const token of parseManifestTokens(path.join(root, "cmake", "sources", name))) {
      if (token.startsWith("src/")) l1Entries.add(token);
    }
  }
  for (const item of [...l1Entries].filter((item) => !productionEntries.has(item)).sort()) {
    errors.push(`L1 manifests reference source not in production manifests: ${item}`);
  }
  for (const item of [...productionEntries]
    .filter(
      (item) =>
        srcActual.has(item) &&
        !l1Entries.has(item) &&
        !globExemptOps.has(item) &&
        !reverseExempt.has(item),
    )
    .sort()) {
    errors.push(`production source missing from L1 manifests: ${item}`);
  }

  const testEntries = new Set<string>();
  for (const name of L1_MANIFESTS) {
    for (const token of parseManifestTokens(path.join(root, "cmake", "sources", name))) {
      if (token.startsWith("tests/")) testEntries.add(token);
    }
  }

  const testRoot = path.join(root, "tests");
  const testActual = new Set(
    isDirectory(testRoot)
      ? walkFiles(testRoot)
          .filter((file) => file.endsWith(".cpp"))
          .map((file) => relativeSource(root, file))
      : [],
  );
  for (const item of [...testEntries].filter((item) => !testActual.has(item)).sort()) {
    errors.push(`L1 manifests list non-existent test source: ${item}`);
  }
  const globPatterns = ["tests/unit/*.cpp", "tests/boundary/*_test.cpp", "tests/integration/*_test.cpp", "tests/cli/process_helper.cpp", "tests/contract/control_shim.cpp", "tests/contract/server.cpp"];
  for (const item of [...testActual].filter((item) => !testEntries.has(item) && !globPatterns.some((pattern) => globMatches(item, pattern))).sort()) {
    errors.push(`test source missing from L1 manifests and test globs: ${item}`);
  }


  return { productionEntries, srcActual, l1Entries, testEntries, testActual, globExemptOps, reverseExempt, errors };
}

function summary(result: ScanResult): string {
  return `source-manifest-guard src/*.cpp=${result.srcActual.size}, production=${result.productionEntries.size}, L1=${result.l1Entries.size}, tests=${result.testEntries.size}, glob-covered ops=${result.globExemptOps.size}, L1-exempt=${result.reverseExempt.size}; bidirectional closure clean`;
}

function report(result: ScanResult): number {
  if (result.errors.length > 0) {
    for (const item of result.errors) console.error(item);
    return 1;
  }

  console.log(summary(result));
  console.log("source-manifest-guard OK");
  return 0;
}

function writeSample(root: string, relative: string, content: string): void {
  const target = path.join(root, relative);
  fs.mkdirSync(path.dirname(target), { recursive: true });
  fs.writeFileSync(target, content, "utf8");
}

function writeSourceList(root: string, name: string, variable: string, sources: string[]): void {
  const body = sources.map((source) => `    ${source}`).join("\n");
  writeSample(root, path.join("cmake", "sources", name), `set(${variable}\n${body})\n`);
}

function writeFixtureManifests(root: string): void {
  for (const name of [...PLUGIN_MANIFESTS, ...L1_MANIFESTS]) {
    writeSample(root, path.join("cmake", "sources", name), "set(FIXTURE_SOURCES)\n");
  }
}

function writeFixture(root: string, spec: FixtureSpec): void {
  writeSample(root, "CMakeLists.txt", "add_library(godot-autopilot SHARED)\n");
  writeFixtureManifests(root);
  writeSourceList(root, "gda_core.cmake", "GDA_CORE_SOURCES", spec.production);
  const l1 = spec.l1 ?? [
    {
      file: "gda_unit_sources.cmake",
      variable: "GDA_UNIT_BUSINESS_SOURCES",
      sources: ["src/core.cpp"],
    },
  ];
  for (const entry of l1) {
    writeSourceList(root, entry.file, entry.variable, entry.sources);
  }
  for (const [name, content] of Object.entries(spec.raw ?? {})) {
    writeSample(root, path.join("cmake", "sources", name), content);
  }
  for (const file of spec.files ?? spec.production) writeSample(root, file, "");
  for (const file of spec.testFiles ?? []) writeSample(root, file, "");
  if (spec.omitManifest) fs.rmSync(path.join(root, "cmake", "sources", spec.omitManifest));
  if (spec.omitSrc) fs.rmSync(path.join(root, "src"), { recursive: true, force: true });
}

function opsGlobDrift(): string | null {
  const file = path.join(ROOT, "tests", "CMakeLists.txt");
  let text: string;
  try {
    text = decodeUtf8Strict(readBytes(file));
  } catch (error) {
    return `tests/CMakeLists.txt read error: ${(error as Error).message}`;
  }
  const block = text.replace(COMMENT_PATTERN, "").match(OPS_GLOB_BLOCK_PATTERN);
  if (!block) return "tests/CMakeLists.txt missing GDA_TOOLS_OPS_SOURCES glob block";
  const actual = [...block[1].matchAll(QUOTED_PATTERN)]
    .map((item) => item[1])
    .map((item) =>
      item.startsWith(CMAKE_SOURCE_PREFIX) ? item.slice(CMAKE_SOURCE_PREFIX.length) : item,
    )
    .sort();
  const expected = [...TEST_OPS_GLOBS].sort();
  if (JSON.stringify(actual) !== JSON.stringify(expected)) {
    return `GDA_TOOLS_OPS_SOURCES glob drift: ${JSON.stringify(actual)} != ${JSON.stringify(expected)}`;
  }
  return null;
}

function runSelfTests(): number {
  const repository = scanRoot(ROOT);
  if (repository.errors.length > 0) {
    for (const item of repository.errors) console.error(item);
    console.error("source-manifest-guard self-test FAIL: repository scan is not clean");
    return 1;
  }
  console.log(summary(repository));

  const drift = opsGlobDrift();
  if (drift !== null) {
    console.error(`source-manifest-guard self-test FAIL: ${drift}`);
    return 1;
  }
  console.log("source-manifest-guard glob drift OK");

  const cases: FixtureCase[] = [
    {
      name: "clean",
      spec: { production: ["src/core.cpp"] },
      expectedErrors: [],
    },
    {
      name: "domains glob 例外",
      spec: { production: ["src/core.cpp", "src/tools/domains/unlisted/unlisted_ops.cpp"] },
      expectedErrors: [],
    },
    {
      name: "base glob 例外",
      spec: { production: ["src/core.cpp", "src/tools/base/standalone_ops.cpp"] },
      expectedErrors: [],
    },
    {
      name: "显式豁免",
      spec: { production: ["src/core.cpp", "src/main.cpp"] },
      expectedErrors: [],
    },
    {
      name: "L1 并集",
      spec: {
        production: ["src/core.cpp", "src/tools/base/tool_args.cpp"],
        l1: [
          {
            file: "gda_unit_sources.cmake",
            variable: "GDA_UNIT_BUSINESS_SOURCES",
            sources: ["src/core.cpp"],
          },
          {
            file: "api_unit_instance_guard.cmake",
            variable: "GDA_UNIT_INSTANCE_GUARD_SOURCES",
            sources: ["src/tools/base/tool_args.cpp"],
          },
        ],
      },
      expectedErrors: [],
    },
    {
      name: "A∖P",
      spec: { production: ["src/core.cpp"], files: ["src/core.cpp", "src/orphan.cpp"] },
      expectedErrors: ["production manifests miss: src/orphan.cpp"],
    },
    {
      name: "P∖A",
      spec: { production: ["src/core.cpp", "src/ghost.cpp"], files: ["src/core.cpp"] },
      expectedErrors: ["production manifests list non-existent source: src/ghost.cpp"],
    },
    {
      name: "L∖P",
      spec: {
        production: ["src/core.cpp"],
        l1: [
          {
            file: "gda_unit_sources.cmake",
            variable: "GDA_UNIT_BUSINESS_SOURCES",
            sources: ["src/core.cpp", "src/unlisted.cpp"],
          },
        ],
      },
      expectedErrors: ["L1 manifests reference source not in production manifests: src/unlisted.cpp"],
    },
    {
      name: "反向缺 L1",
      spec: { production: ["src/core.cpp", "src/plain.cpp"] },
      expectedErrors: ["production source missing from L1 manifests: src/plain.cpp"],
    },
    {
      name: "后缀陷阱",
      spec: { production: ["src/core.cpp", "src/tools/domains/unlisted/unlisted_extra.cpp"] },
      expectedErrors: [
        "production source missing from L1 manifests: src/tools/domains/unlisted/unlisted_extra.cpp",
      ],
    },
    {
      name: "层级陷阱",
      spec: { production: ["src/core.cpp", "src/tools/domains/a/b/deep_ops.cpp"] },
      expectedErrors: [
        "production source missing from L1 manifests: src/tools/domains/a/b/deep_ops.cpp",
      ],
    },
    {
      name: "变量引用忽略",
      spec: {
        production: ["src/core.cpp"],
        raw: {
          "gda_core.cmake": "set(GDA_CORE_SOURCES\n    src/core.cpp\n    ${EXTRA_SOURCES})\n",
          "gda_unit_sources.cmake": "set(GDA_UNIT_BUSINESS_SOURCES\n    src/core.cpp\n    ${GDA_TOOLS_OPS_SOURCES})\n",
        },
      },
      expectedErrors: [],
    },
    {
      name: "可选清单读错误",
      spec: { production: ["src/core.cpp"], omitManifest: "api_unit_instance_guard.cmake" },
      expectedErrors: [],
      expectedReadError: "api_unit_instance_guard.cmake",
    },
    {
      name: "tests token 存在",
      spec: {
        production: ["src/core.cpp"],
        l1: [
          {
            file: "api_unit_contract.cmake",
            variable: "GDA_UNIT_CONTRACT_SOURCES",
            sources: ["src/core.cpp", "tests/boundary/sample_test.cpp"],
          },
        ],
        testFiles: ["tests/boundary/sample_test.cpp"],
      },
      expectedErrors: [],
    },
    {
      name: "tests token 幽灵",
      spec: {
        production: ["src/core.cpp"],
        l1: [
          {
            file: "api_unit_contract.cmake",
            variable: "GDA_UNIT_CONTRACT_SOURCES",
            sources: ["src/core.cpp", "tests/boundary/deleted_test.cpp"],
          },
        ],
        testFiles: ["tests/boundary/sample_test.cpp"],
      },
      expectedErrors: [
        "L1 manifests list non-existent test source: tests/boundary/deleted_test.cpp",
      ],
    },
    {
      name: "src 目录缺失",
      spec: { production: ["src/core.cpp"], files: [], omitSrc: true },
      expectedErrors: ["src directory is not a directory: src"],
    },
  ];

  for (const testCase of cases) {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), "gda-source-manifest-"));
    try {
      writeFixture(root, testCase.spec);
      let result: ScanResult | null = null;
      let readError = "";
      try {
        result = scanRoot(root);
      } catch (error) {
        if (!(error instanceof ManifestReadError)) throw error;
        readError = (error as Error).message;
      }
      if (testCase.expectedReadError !== undefined) {
        if (!readError.includes(testCase.expectedReadError)) {
          console.error(
            `source-manifest-guard self-test FAIL: ${testCase.name}: ${readError || "no read error"}`,
          );
          return 1;
        }
      } else {
        if (result === null) {
          console.error(`source-manifest-guard self-test FAIL: ${testCase.name}: no scan result`);
          return 1;
        }
        const actual = [...result.errors].sort();
        const expected = [...testCase.expectedErrors].sort();
        if (JSON.stringify(actual) !== JSON.stringify(expected)) {
          console.error(
            `source-manifest-guard self-test FAIL: ${testCase.name}: ${JSON.stringify(actual)} != ${JSON.stringify(expected)}`,
          );
          return 1;
        }
      }
      console.log(`source-manifest-guard self-test OK: ${testCase.name}`);
    } finally {
      fs.rmSync(root, { recursive: true, force: true });
    }
  }

  console.log("source-manifest-guard self-test OK");
  return 0;
}

function main(): number {
  const args = process.argv.slice(2);
  try {
    if (args.length === 1 && args[0] === "--list") {
      for (const item of [...scanRoot(ROOT).productionEntries].sort()) console.log(item);
      return 0;
    }
    if (args.length === 1 && args[0] === "--self-test") return runSelfTests();
    let root = ROOT;
    if (args.length === 2 && args[0] === "--root") {
      root = path.resolve(args[1]);
    } else if (args.length > 0) {
      console.error("usage: source_manifest_guard.ts [--root <dir>] [--self-test]");
      return 2;
    }
    if (!fs.existsSync(root) || !fs.statSync(root).isDirectory()) {
      console.error(`source-manifest-guard: root is not a directory: ${root}`);
      return 2;
    }
    return report(scanRoot(root));
  } catch (error) {
    if (error instanceof ManifestReadError) {
      console.error(error.message);
      return 2;
    }
    throw error;
  }
}

process.exitCode = main();
