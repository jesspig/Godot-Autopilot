import fs from "node:fs";
import os from "node:os";
import type { Dirent } from "node:fs";
import path from "node:path";

import {
  ROOT,
  decodeUtf8Strict,
  isDirectory,
  readBytes,
  toPosix,
  walkFiles,
} from "./guard_support";

const REF_PATTERN = /github:jesspig\/Godot-Autopilot#([^\s"')]+)/g;
const CLI_VERSION_PATTERN = /CLI_VERSION\s*=\s*"([^"]+)"/;
const VERSION_SHAPE = /^0\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?$/;
const ALLOWED_NON_VERSION_REFS = new Set(["develop", "<VERSION>"]);
const MIN_VERSION_PINS = 0;

function splitLines(text: string): string[] {
  const lines: string[] = [];
  const pattern = /\r\n|[\n\r\v\f\u001c-\u001e\u0085\u2028\u2029]/g;
  let start = 0;
  for (const match of text.matchAll(pattern)) {
    const index = match.index ?? 0;
    lines.push(text.slice(start, index));
    start = index + match[0].length;
  }
  if (start < text.length) lines.push(text.slice(start));
  return lines;
}

function relativeLabel(root: string, file: string): string {
  return toPosix(path.relative(root, file));
}

function readText(root: string, file: string, errors: string[], required: boolean): string | null {
  let data: Buffer;
  try {
    data = readBytes(file);
  } catch (error) {
    if (required) errors.push(`${relativeLabel(root, file)}: read error: ${(error as Error).message}`);
    return null;
  }
  try {
    return decodeUtf8Strict(data);
  } catch (error) {
    if (required) errors.push(`${relativeLabel(root, file)}: decode error: ${(error as Error).message}`);
    return null;
  }
}

function collectScanFiles(root: string): Array<[string, string]> {
  const files = new Map<string, string>();
  const skillsDir = path.join(root, "skills");
  if (isDirectory(skillsDir)) {
    for (const file of walkFiles(skillsDir)) {
      files.set(relativeLabel(root, file), file);
    }
  }
  let rootEntries: Dirent[];
  try {
    rootEntries = fs.readdirSync(root, { withFileTypes: true });
  } catch {
    rootEntries = [];
  }
  for (const entry of rootEntries) {
    if (entry.isFile() && /^(README|INSTALL).*\.md$/.test(entry.name)) {
      files.set(entry.name, path.join(root, entry.name));
    }
  }
  return [...files.entries()].sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0));
}

type ScanOutput = {
  errors: string[];
  mismatches: Array<[string, number, string, string]>;
  pinCount: number;
  fileCount: number;
  nonVersionRefs: number;
  version: string;
};

function scan(root: string): ScanOutput {
  const errors: string[] = [];
  const checked: Array<[string, number, string, string]> = [];
  let nonVersionRefs = 0;
  let version = "";

  const versionText = readText(root, path.join(root, "VERSION"), errors, true);
  if (versionText !== null) {
    version = versionText.trim();
    if (version === "") errors.push("VERSION: no version value found");
    else if (!VERSION_SHAPE.test(version))
      errors.push(`VERSION: malformed version value: ${version}`);
    else checked.push(["VERSION", 1, version, "VERSION"]);
  }

  const cliFile = path.join(root, "cli", "src", "version.ts");
  const cliText = readText(root, cliFile, errors, true);
  if (cliText !== null) {
    const match = CLI_VERSION_PATTERN.exec(cliText);
    if (match === null) {
      errors.push("cli/src/version.ts: no CLI_VERSION found");
    } else {
      const prefix = cliText.slice(0, match.index);
      const lineno = (prefix.match(/\n/g)?.length ?? 0) + 1;
      checked.push([relativeLabel(root, cliFile), lineno, match[1], "CLI_VERSION"]);
    }
  }

  const scanFiles = collectScanFiles(root);
  for (const [rel, file] of scanFiles) {
    const text = readText(root, file, errors, false);
    if (text === null) continue;
    const lines = splitLines(text);
    for (let index = 0; index < lines.length; index += 1) {
      for (const match of lines[index].matchAll(REF_PATTERN)) {
        const ref = match[1];
        if (/^[0-9]/.test(ref)) {
          checked.push([rel, index + 1, ref, `${rel} pin`]);
        } else if (ALLOWED_NON_VERSION_REFS.has(ref)) {
          nonVersionRefs += 1;
        } else {
          errors.push(`${rel}:${index + 1}: unknown ref kind: ${ref}`);
        }
      }
    }
  }

  const pinCount = checked.length - 2;
  if (pinCount < MIN_VERSION_PINS) {
    errors.push(`version pins below minimum: ${pinCount} < ${MIN_VERSION_PINS}`);
  }

  return {
    errors,
    mismatches: checked.filter((item) => item[2] !== version),
    pinCount,
    fileCount: scanFiles.length,
    nonVersionRefs,
    version,
  };
}

function report(root: string): number {
  const result = scan(root);
  if (result.errors.length > 0) {
    for (const item of result.errors) console.error(item);
    return 2;
  }
  if (result.mismatches.length > 0) {
    console.log(`expected = ${result.version} (VERSION)`);
    for (const [rel, lineno, value, label] of result.mismatches) {
      console.log(`${rel}:${lineno} = ${value} (${label})`);
    }
    return 1;
  }
  console.log(
    `version-sync-guard scanned ${result.fileCount} files, checked ${result.pinCount} version pins (minimum ${MIN_VERSION_PINS}), ${result.nonVersionRefs} non-version refs`,
  );
  console.log("version-sync-guard OK");
  return 0;
}

function writeSample(root: string, relative: string, content: string): void {
  const target = path.join(root, relative);
  fs.mkdirSync(path.dirname(target), { recursive: true });
  fs.writeFileSync(target, content, "utf8");
}

function runSelfTests(): number {
  const cases: Array<{
    name: string;
    version: string;
    cliVersion: string;
    readme: string;
    expectErrors: string[];
    expectMismatch: boolean;
  }> = [
    {
      name: "clean",
      version: "0.3.7-dev",
      cliVersion: 'export const CLI_VERSION = "0.3.7-dev";\n',
      readme: "pin: github:jesspig/Godot-Autopilot#0.3.7-dev\n",
      expectErrors: [],
      expectMismatch: false,
    },
    {
      name: "mismatched pin",
      version: "0.3.7-dev",
      cliVersion: 'export const CLI_VERSION = "0.3.7-dev";\n',
      readme: "pin: github:jesspig/Godot-Autopilot#0.2.7\n",
      expectErrors: [],
      expectMismatch: true,
    },
    {
      name: "malformed pin",
      version: "0.3.7-dev",
      cliVersion: 'export const CLI_VERSION = "0.3.7-dev";\n',
      readme: "pin: github:jesspig/Godot-Autopilot#not-a-version\n",
      expectErrors: ["README.md:1: unknown ref kind: not-a-version"],
      expectMismatch: false,
    },
    {
      name: "malformed version",
      version: "1.2.3",
      cliVersion: 'export const CLI_VERSION = "1.2.3";\n',
      readme: "pin: github:jesspig/Godot-Autopilot#1.2.3\n",
      expectErrors: ["VERSION: malformed version value: 1.2.3"],
      expectMismatch: false,
    },
    {
      name: "mismatched CLI_VERSION",
      version: "0.3.7-dev",
      cliVersion: 'export const CLI_VERSION = "0.3.6-dev";\n',
      readme: "pin: github:jesspig/Godot-Autopilot#0.3.7-dev\n",
      expectErrors: [],
      expectMismatch: true,
    },
  ];

  for (const testCase of cases) {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), "gda-version-guard-"));
    try {
      writeSample(root, "VERSION", `${testCase.version}\n`);
      writeSample(root, path.join("cli", "src", "version.ts"), testCase.cliVersion);
      writeSample(root, "README.md", testCase.readme);
      const result = scan(root);
      const errors = [...result.errors].sort();
      const expectedErrors = [...testCase.expectErrors].sort();
      if (JSON.stringify(errors) !== JSON.stringify(expectedErrors)) {
        console.error(
          `self-test FAIL: ${testCase.name}: errors ${JSON.stringify(errors)} != ${JSON.stringify(expectedErrors)}`,
        );
        return 1;
      }
      if ((result.mismatches.length > 0) !== testCase.expectMismatch) {
        console.error(
          `self-test FAIL: ${testCase.name}: mismatches ${JSON.stringify(result.mismatches)} unexpected (want ${testCase.expectMismatch})`,
        );
        return 1;
      }
      console.log(`version-sync-guard self-test OK: ${testCase.name}`);
    } finally {
      fs.rmSync(root, { recursive: true, force: true });
    }
  }
  console.log("version-sync-guard self-test OK");
  return 0;
}

function main(): number {
  const args = process.argv.slice(2);
  if (args.length === 1 && args[0] === "--self-test") return runSelfTests();
  if (args.length > 0) {
    console.error("usage: version-sync-guard.ts [--self-test]");
    return 2;
  }
  return report(ROOT);
}

process.exitCode = main();
