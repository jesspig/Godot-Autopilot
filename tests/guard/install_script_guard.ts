import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import { ROOT, decodeUtf8Strict, readBytes } from "./guard_support";
import { runVerifier } from "./install_script_verify";

const SHELL_PATH = path.join(ROOT, "scripts", "install.sh");
const POWERSHELL_PATH = path.join(ROOT, "scripts", "install.ps1");
const VERIFIER_PATH = path.join(ROOT, "scripts", "verify_release.ts");

function readText(file: string): string {
  return decodeUtf8Strict(readBytes(file));
}

function countMatches(text: string, pattern: RegExp): number {
  return Array.from(text.matchAll(pattern)).length;
}

function checkScripts(root: string): string[] {
  const errors: string[] = [];
  const shell = readText(path.join(root, "scripts", "install.sh"));
  const powershell = readText(path.join(root, "scripts", "install.ps1"));
  const verifier = readText(path.join(root, "scripts", "verify_release.ts"));
  const combined = shell + "\n" + powershell + "\n" + verifier;

  if (!shell.includes("--dry-run") || !powershell.includes("[switch]$DryRun")) errors.push("installer scripts must keep --version and --dry-run");
  if (!shell.includes("--version") || !powershell.includes("[string]$Version")) errors.push("installer scripts must keep --version");
  if (!shell.includes("install plugin --project") || !shell.includes("install skills")) errors.push("install.sh must delegate to gda install");
  if (!powershell.includes(`"install", "plugin", "--project"`) || !powershell.includes(`"install", "skills"`)) errors.push("install.ps1 must delegate to gda install");
  if (!combined.includes("sha256sums.txt.sig")) errors.push("installer scripts must require the detached signature");
  if (!combined.includes("gda-sig-v1") && !combined.includes("verifySignedManifest")) errors.push("installer scripts must use the signed manifest trust path");
  if (!/verifySignedManifest\s*\(\s*fs\.readFileSync\s*\([^)]*manifest[^)]*\)\s*,\s*fs\.readFileSync\s*\([^)]*sig/.test(verifier)) errors.push("verifier must reuse the T-21 trust module with manifest and signature");
  if (!verifier.includes("createHash") || !verifier.includes("sha256")) errors.push("verifier must check the asset sha256");
  if (!shell.includes("verify_release.ts") || !powershell.includes("verify_release.ts")) errors.push("installer scripts must invoke the signature verifier");

  const forbidden = [/\btar\s+-xzf\b/, /\bunzip\s+-q\b/, /\bbsdtar\b/, /\bExpand-Archive\b/, /\bGet-FileHash\b/, /\bshasum\b/, /\bsha256sum\b/, /cache\/manifests/, /cache\\manifests/, /Write-UpdateManifest/, /write_update_manifest/, /cat\s*>.*\.json/, /Assert-Checksum/, /verify_checksum/];
  for (const pattern of forbidden) {
    if (pattern.test(shell + "\n" + powershell)) errors.push(`installer scripts reimplement bootstrap work: ${pattern.source}`);
  }

  const powershellArchive = powershell.slice(powershell.indexOf("function Expand-VerifiedArchive"), powershell.indexOf("if ([string]::IsNullOrEmpty($Project)"));
  if (!powershellArchive.includes("Assert-NoEscape")) errors.push("PowerShell archive extraction must check path containment");
  if (!powershellArchive.includes("[IO.Path]::GetFullPath")) errors.push("PowerShell archive extraction must normalize entry paths");
  if (!/\.Contains\("\.\."\)/.test(powershellArchive)) errors.push("PowerShell archive extraction must reject parent-directory entries");
  if (!/\^\[A-Za-z\]:/.test(powershellArchive)) errors.push("PowerShell archive extraction must reject drive-qualified entries");

  if (countMatches(shell, /curl -fsSL/g) > 4) errors.push("install.sh downloads more than the signed manifest, signature, and CLI asset");
  if (countMatches(powershell, /Invoke-WebRequest/g) > 4) errors.push("install.ps1 downloads more than the signed manifest, signature, and CLI asset");
  return errors;
}

function runSampleTests(root: string): string[] {
  const errors: string[] = [];
  const cases = [
    ["valid signed release", {}, 0] as const,
    ["tampered CLI asset", { tamperedAsset: true }, 1] as const,
    ["missing detached signature", { unsigned: true }, 1] as const,
    ["unknown key id", { wrongKey: true }, 1] as const,
  ];
  for (const [name, options, expected] of cases) {
    const result = runVerifier(root, options);
    if (result.code !== expected) errors.push(`${name}: expected exit ${expected}, got ${result.code}`);
  }
  return errors;
}

function runSelfTests(): number {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), "gda-install-script-guard-"));
  try {
    for (const dir of ["scripts", "cli", "cli/src"]) fs.mkdirSync(path.join(temp, dir), { recursive: true });
    const goodShell = [
      `VERSION=""`,
      `--version)`,
      `--dry-run)`,
      `curl -fsSL "$GITHUB_BASE/download/$tag/sha256sums.txt" -o "$CACHE_DIR/sha256sums.txt"`,
      `curl -fsSL "$GITHUB_BASE/download/$tag/sha256sums.txt.sig" -o "$CACHE_DIR/sha256sums.txt.sig"`,
      `bun "$SCRIPT_DIR/verify_release.ts" "$CACHE_DIR/sha256sums.txt" "$CACHE_DIR/sha256sums.txt.sig" "$CACHE_DIR/$ASSET" "$ASSET"`,
      `"$TARGET" install plugin --project "$PROJECT"`,
      `"$TARGET" install skills --force`,
      ``,
    ].join("\n");
    const goodPowerShell = [
      `[string]$Version = ""`,
      `[switch]$DryRun`,
      `$Sums = "sha256sums.txt"`,
      `if (-not (Test-Path $Sums)) {`,
      `  throw "checksum file missing: $Sums"`,
      `}`,
      `function Expand-VerifiedArchive([string]$ArchivePath, [string]$Destination) {`,
      `  $root = [IO.Path]::GetFullPath($Destination)`,
      `  if ($relative.Contains("..") -or $relative.StartsWith("/")) { throw "unsafe path in archive: $relative" }`,
      `  if ($relative -match "^[A-Za-z]:") { throw "unsafe path in archive: $relative" }`,
      `  Assert-NoEscape $root $target`,
      `}`,
      `& bun (Join-Path $ScriptDir "verify_release.ts") $Sums $Sig $Asset $AssetName`,
      `Invoke-Process $target @("install", "plugin", "--project", $Project)`,
      `Invoke-Process $target @("install", "skills", "--force")`,
      ``,
    ].join("\n");
    const goodVerifier = [
      `import { createHash } from "node:crypto";`,
      `const { verifySignedManifest } = await import(path.join(root, "cli", "src", "trust.ts"));`,
      `const manifest = verifySignedManifest(fs.readFileSync(manifestPath), fs.readFileSync(signaturePath));`,
      `const actual = createHash("sha256").update(fs.readFileSync(assetPath)).digest("hex");`,
      ``,
    ].join("\n");
    fs.writeFileSync(path.join(temp, "scripts", "install.sh"), goodShell, "utf8");
    fs.writeFileSync(path.join(temp, "scripts", "install.ps1"), goodPowerShell, "utf8");
    fs.writeFileSync(path.join(temp, "scripts", "verify_release.ts"), goodVerifier, "utf8");
    const baseline = checkScripts(temp);
    if (baseline.length > 0) {
      for (const item of baseline) console.error(`self-test FAIL: baseline: ${item}`);
      return 1;
    }
    const badCases: Array<[string, string, string, string]> = [
      ["shell extracts archive", goodShell + "\ntar -xzf archive.tar.gz -C dest\n", goodPowerShell, goodVerifier],
      ["shell writes manifest", goodShell + "\ncat > cli-version.json <<EOF\n{}\nEOF\n", goodPowerShell, goodVerifier],
      ["powershell extracts archive", goodShell, goodPowerShell + "\nExpand-Archive -Path a.zip -DestinationPath b\n", goodVerifier],
      ["powershell hashes asset", goodShell, goodPowerShell + "\nGet-FileHash a.zip -Algorithm SHA256\n", goodVerifier],
      ["verifier skips signature", goodShell, goodPowerShell, goodVerifier.replace("verifySignedManifest(fs.readFileSync(manifestPath), fs.readFileSync(signaturePath))", "fs.readFileSync(manifestPath)")],
      ["missing dry-run", goodShell.replace("--dry-run)", "--unknown)"), goodPowerShell, goodVerifier],
      ["powershell missing path guard", goodShell, goodPowerShell.replace(`Assert-NoEscape $root $target`, ``), goodVerifier],
    ];
    for (const [name, shellText, powershellText, verifierText] of badCases) {
      fs.writeFileSync(path.join(temp, "scripts", "install.sh"), shellText, "utf8");
      fs.writeFileSync(path.join(temp, "scripts", "install.ps1"), powershellText, "utf8");
      fs.writeFileSync(path.join(temp, "scripts", "verify_release.ts"), verifierText, "utf8");
      const errors = checkScripts(temp);
      if (errors.length === 0) {
        console.error(`self-test FAIL: ${name}: no violation detected`);
        return 1;
      }
      console.log(`install-script-guard self-test OK: ${name}: ${errors[0]}`);
    }
    const samples = runSampleTests(ROOT);
    for (const item of samples) {
      console.error(`self-test FAIL: ${item}`);
      return 1;
    }
    console.log("install-script-guard self-test OK: valid/tampered/unsigned/wrong-key");
    console.log("install-script-guard self-test OK");
    return 0;
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
}

function main(): number {
  const args = process.argv.slice(2);
  if (args.length === 1 && args[0] === "--self-test") return runSelfTests();
  if (args.length > 0) {
    console.error("usage: install_script_guard.ts [--self-test]");
    return 2;
  }
  for (const file of [SHELL_PATH, POWERSHELL_PATH, VERIFIER_PATH]) {
    if (!fs.existsSync(file)) {
      console.error(`install-script-guard: missing ${path.relative(ROOT, file)}`);
      return 2;
    }
  }
  const errors = [...checkScripts(ROOT), ...runSampleTests(ROOT)];
  if (errors.length > 0) {
    for (const item of errors) console.error(`install-script-guard: ${item}`);
    return 1;
  }
  console.log("install-script-guard: OK");
  return 0;
}

process.exitCode = main();