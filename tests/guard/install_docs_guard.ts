import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import { ROOT, decodeUtf8Strict, readBytes } from "./guard_support";

const INSTALL_PATH = path.join(ROOT, "INSTALL.md");
const SHELL_PATH = path.join(ROOT, "scripts", "install.sh");
const POWERSHELL_PATH = path.join(ROOT, "scripts", "install.ps1");
const TUI_PATH = path.join(ROOT, "devtools", "tui.ts");

type Contract = {
  shellFlags: Set<string>;
  powershellFlags: Set<string>;
  documentFlags: Set<string>;
  shellDefaultVerify: boolean;
  powershellDefaultVerify: boolean;
  shellDefaultPlugin: boolean;
  powershellDefaultPlugin: boolean;
  scriptUsesSudo: boolean;
  scriptWritesSystemDir: boolean;
  documentMentionsVerify: boolean;
  documentMentionsNoElevation: boolean;
  documentMentionsLoopback: boolean;
  documentMentionsUserDirs: boolean;
  documentManualPluginChecksum: boolean;
  shellMissingManifestFails: boolean;
  powershellMissingManifestFails: boolean;
  tuiDeployReplacesAddon: boolean;
};

function readText(file: string): string | null {
  try {
    return decodeUtf8Strict(readBytes(file));
  } catch {
    return null;
  }
}

function flagsFromShell(text: string): Set<string> {
  const found = new Set<string>();
  for (const match of text.matchAll(/^\s*(--[a-z][a-z-]*)\)/gm)) found.add(match[1]);
  for (const match of text.matchAll(/printf\s+'[^']*(--[a-z][a-z-]*)/g)) found.add(match[1]);
  return found;
}

function flagsFromPowershell(text: string): Set<string> {
  const found = new Set<string>();
  const block = /\[switch\]\$([A-Za-z]+)/g;
  for (const match of text.matchAll(block)) found.add("-" + match[1]);
  const powershellNames = new Set(["Project", "Skills", "SkillsProject", "NoPath", "NoPlugin", "SkipChecksum", "DryRun"]);
  for (const name of powershellNames) {
    if (new RegExp("\\$" + name + "\\b").test(text)) found.add("-" + name);
  }
  return found;
}

function flagsFromDocument(text: string): Set<string> {
  const found = new Set<string>();
  for (const match of text.matchAll(/`(--[a-z][a-z-]*)/g)) found.add(match[1]);
  return found;
}

function contract(root: string): Contract {
  const install = readText(path.join(root, "INSTALL.md")) ?? "";
  const shell = readText(path.join(root, "scripts", "install.sh")) ?? "";
  const powershell = readText(path.join(root, "scripts", "install.ps1")) ?? "";
  const tui = readText(path.join(root, "devtools", "tui.ts")) ?? "";
  const docLower = install.toLowerCase();
  return {
    shellFlags: flagsFromShell(shell),
    powershellFlags: flagsFromPowershell(powershell),
    documentFlags: flagsFromDocument(install),
    shellDefaultVerify: /NO_VERIFY=0/.test(shell),
    powershellDefaultVerify: /\[switch\]\$SkipChecksum/.test(powershell),
    shellDefaultPlugin: /NO_PLUGIN=0/.test(shell),
    powershellDefaultPlugin: /\[switch\]\$NoPlugin/.test(powershell),
    scriptUsesSudo: /\bsudo\b|RunAs Administrator|Start-Process[^\n]+-Verb\s+RunAs/i.test(shell + "\n" + powershell),
    scriptWritesSystemDir: /\/usr\/local\/bin|C:\\Program Files/.test(shell + "\n" + powershell),
    documentMentionsVerify: docLower.includes("checksum"),
    documentMentionsNoElevation:
      docLower.includes("never use `sudo`") || docLower.includes("administrator rights"),
    documentMentionsLoopback: docLower.includes("loopback"),
    documentMentionsUserDirs: docLower.includes("~/.agents/skills"),
    documentManualPluginChecksum:
      install.includes("grep '  addons.zip$' sha256sums.txt | sha256sum -c -") &&
      install.includes("Get-FileHash addons.zip -Algorithm SHA256"),
    shellMissingManifestFails: /if \[ ! -f "\$sums" \]; then\s*fail "checksum file missing/.test(shell),
    powershellMissingManifestFails: /if \(-not \(Test-Path \$Sums\)\) \{\s*throw "checksum file missing/.test(powershell),
    tuiDeployReplacesAddon:
      tui.includes("addons/godot-autopilot") &&
      tui.includes("旧版本保留为备份") &&
      !/\.godot 与 addons/.test(tui),
  };
}

function check(root: string): string[] {
  const errors: string[] = [];
  const data = contract(root);
  const requiredShell = ["--project", "--skills", "--skills-project", "--no-plugin", "--skip-checksum", "--dry-run"];
  const requiredPowershell = ["-Project", "-Skills", "-SkillsProject", "-NoPlugin", "-SkipChecksum", "-DryRun"];
const requiredDocument = ["--skip-checksum"];
  for (const flag of requiredShell) if (!data.shellFlags.has(flag)) errors.push(`install.sh missing flag: ${flag}`);
  for (const flag of requiredPowershell) if (!data.powershellFlags.has(flag)) errors.push(`install.ps1 missing flag: ${flag}`);
  for (const flag of requiredDocument) if (!data.documentFlags.has(flag)) errors.push(`INSTALL.md missing flag: ${flag}`);
  if (!data.shellDefaultVerify) errors.push("install.sh does not default to checksum verification");
  if (!data.powershellDefaultVerify) errors.push("install.ps1 does not default to checksum verification");
  if (!data.shellDefaultPlugin) errors.push("install.sh does not default to plugin install");
  if (!data.powershellDefaultPlugin) errors.push("install.ps1 does not default to plugin install");
  if (data.scriptUsesSudo) errors.push("installer scripts must not use sudo or elevation");
  if (data.scriptWritesSystemDir) errors.push("installer scripts must not write system directories");
  if (!data.documentMentionsVerify) errors.push("INSTALL.md omits checksum verification");
  if (!data.documentMentionsNoElevation) errors.push("INSTALL.md omits the no-elevation rule");
  if (!data.documentMentionsLoopback) errors.push("INSTALL.md omits the loopback rule");
  if (!data.documentMentionsUserDirs) errors.push("INSTALL.md omits user-directory install paths");
  if (!data.documentManualPluginChecksum) errors.push("INSTALL.md manual plugin path omits checksum verification");
  if (!data.shellMissingManifestFails) errors.push("install.sh must fail when the checksum manifest is missing");
  if (!data.powershellMissingManifestFails) errors.push("install.ps1 must fail when the checksum manifest is missing");
  if (!data.tuiDeployReplacesAddon) errors.push("devtools/tui.ts Release deploy prompt must describe addon replacement with backup");
  for (const [label, file] of [
    ["install.sh", SHELL_PATH],
    ["install.ps1", POWERSHELL_PATH],
    ["INSTALL.md", INSTALL_PATH],
  ] as const) {
    const text = readText(file) ?? "";
    for (const forbidden of ["ATOMGIT", "GDA_ATOMGIT_BASE"]) {
      if (text.includes(forbidden)) errors.push(`${label} still references ${forbidden}`);
    }
  }
  return errors;
}

function runSelfTests(): number {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), "gda-install-docs-"));
  try {
    fs.mkdirSync(path.join(temp, "scripts"), { recursive: true });
    fs.mkdirSync(path.join(temp, "devtools"), { recursive: true });
    const goodShell = [
      "NO_VERIFY=0", "NO_PLUGIN=0",
      "case \"$1\" in",
      "  --project) shift ;;", "  --skills) shift ;;", "  --skills-project) shift ;;",
      "  --no-plugin) shift ;;", "  --skip-checksum) shift ;;", "  --dry-run) shift ;;",
      "esac",
      "if [ ! -f \"$sums\" ]; then", "  fail \"checksum file missing: $sums\"", "fi", "",
    ].join("\n");
    const goodPowershell = [
      "param(", "  [string]$Project = \"\",", "  [switch]$Skills,", "  [switch]$SkillsProject,",
      "  [switch]$NoPlugin,", "  [switch]$SkipChecksum,", "  [switch]$DryRun", ")",
      "function Assert-Checksum([string]$File, [string]$Sums) {",
      "  if (-not (Test-Path $Sums)) {", "    throw \"checksum file missing: $Sums\"", "  }", "}", "",
    ].join("\n");
    const goodDocument = [
      "Use `--project` `--skills` `--skills-project` `--skip-checksum`.",
      "Never use sudo or administrator rights. Keep the port on loopback only.",
      "Install into ~/.agents/skills and verify sha256sums.txt.",
      "grep '  addons.zip$' sha256sums.txt | sha256sum -c -",
      "$expected = (Get-FileHash addons.zip -Algorithm SHA256).Hash.ToLower()", "",
    ].join("\n");
    const goodTui = [
      "message: `Release 部署会替换 addons/godot-autopilot，旧版本保留为备份，继续？`,", "",
    ].join("\n");
    fs.writeFileSync(path.join(temp, "scripts", "install.sh"), goodShell, "utf8");
    fs.writeFileSync(path.join(temp, "scripts", "install.ps1"), goodPowershell, "utf8");
    fs.writeFileSync(path.join(temp, "INSTALL.md"), goodDocument, "utf8");
    fs.writeFileSync(path.join(temp, "devtools", "tui.ts"), goodTui, "utf8");
    const baseline = check(temp);
    if (baseline.length > 0) {
      for (const item of baseline) console.error(`self-test FAIL: baseline: ${item}`);
      return 1;
    }
    const badCases: Array<[string, string, string, string, string]> = [
      ["missing shell flag", goodShell.replace("--skip-checksum", "--unknown"), goodPowershell, goodDocument, goodTui],
      ["skip by default", goodShell.replace("NO_VERIFY=0", "NO_VERIFY=1"), goodPowershell, goodDocument, goodTui],
      ["elevation", goodShell + "\nsudo cp x y\n", goodPowershell, goodDocument, goodTui],
      ["doc missing flag", goodShell, goodPowershell, goodDocument.replace("--skip-checksum", ""), goodTui],
      ["doc allows non-loopback", goodShell, goodPowershell, goodDocument.replace("loopback only", "a public address"), goodTui],
      ["doc missing manual checksum", goodShell, goodPowershell, goodDocument.replace("sha256sum -c -", "true"), goodTui],
      ["shell allows missing manifest", goodShell.replace("fail \"checksum file missing", "return 0 #"), goodPowershell, goodDocument, goodTui],
      ["powershell allows missing manifest", goodShell, goodPowershell.replace("throw \"checksum file missing", "Write-Warning \"skipping\" #"), goodDocument, goodTui],
      ["tui still claims cleanup", goodShell, goodPowershell, goodDocument, goodTui.replace("旧版本保留为备份", "清理 .godot")],
    ];
    for (const [name, shellText, powershellText, docText, tuiText] of badCases) {
      fs.writeFileSync(path.join(temp, "scripts", "install.sh"), shellText, "utf8");
      fs.writeFileSync(path.join(temp, "scripts", "install.ps1"), powershellText, "utf8");
      fs.writeFileSync(path.join(temp, "INSTALL.md"), docText, "utf8");
      fs.writeFileSync(path.join(temp, "devtools", "tui.ts"), tuiText, "utf8");
      const errors = check(temp);
      if (errors.length === 0) {
        console.error(`self-test FAIL: ${name}: no violation detected`);
        return 1;
      }
      console.log(`install-docs-guard self-test OK: ${name}: ${errors[0]}`);
    }
    console.log("install-docs-guard self-test OK");
    return 0;
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
}

function main(): number {
  const args = process.argv.slice(2);
  if (args.length === 1 && args[0] === "--self-test") return runSelfTests();
  if (args.length > 0) {
    console.error("usage: install_docs_guard.ts [--self-test]");
    return 2;
  }
  for (const file of [INSTALL_PATH, SHELL_PATH, POWERSHELL_PATH, TUI_PATH]) {
    if (!fs.existsSync(file)) {
      console.error(`install-docs-guard: missing ${path.relative(ROOT, file)}`);
      return 2;
    }
  }
  const errors = check(ROOT);
  if (errors.length > 0) {
    for (const item of errors) console.error(`install-docs-guard: ${item}`);
    return 1;
  }
  console.log("install-docs-guard: OK");
  return 0;
}

process.exitCode = main();
