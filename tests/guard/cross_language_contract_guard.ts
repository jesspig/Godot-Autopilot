import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import { ROOT, decodeUtf8Strict, readBytes } from "./guard_support";

type TokenKind = "word" | "number" | "string" | "punct";
type Token = { kind: TokenKind; value: string };
type Diagnostics = string[];

const CPP_ERROR_TABLE = "src/util/tool_outcome.hpp";
const CPP_ENVELOPE = "src/core/protocol/gcp_envelope.hpp";
const CPP_ENDPOINT = "src/core/server_context.cpp";
const CLI_ERRORS = "cli/src/errors.ts";
const CLI_PROTOCOL_VERSION = "cli/src/protocol-version.ts";
const CLI_INSTANCES = "cli/src/instances.ts";
const FIXTURE_ERRORS = "tests/contract/fixtures/error_codes.json";
const FIXTURE_PROTOCOL = "tests/contract/fixtures/protocol.json";

function tokenize(text: string): Token[] {
  const tokens: Token[] = [];
  let index = 0;
  while (index < text.length) {
    const ch = text[index];
    if (ch === undefined) break;
    if (/\s/.test(ch)) {
      index += 1;
      continue;
    }
    if (ch === "/" && text[index + 1] === "/") {
      while (index < text.length && text[index] !== "\n") index += 1;
      continue;
    }
    if (ch === "/" && text[index + 1] === "*") {
      const end = text.indexOf("*/", index + 2);
      index = end < 0 ? text.length : end + 2;
      continue;
    }
    if (ch === '"' || ch === "'") {
      let cursor = index + 1;
      let value = "";
      while (cursor < text.length) {
        const current = text[cursor];
        if (current === "\\") {
          value += text[cursor + 1] ?? "";
          cursor += 2;
          continue;
        }
        if (current === ch) {
          cursor += 1;
          break;
        }
        value += current ?? "";
        cursor += 1;
      }
      tokens.push({ kind: "string", value });
      index = cursor;
      continue;
    }
    if (/[0-9]/.test(ch)) {
      let cursor = index;
      while (cursor < text.length && /[0-9a-fA-FxX]/.test(text[cursor] ?? "")) cursor += 1;
      tokens.push({ kind: "number", value: text.slice(index, cursor) });
      index = cursor;
      continue;
    }
    if (/[A-Za-z_$]/.test(ch)) {
      let cursor = index;
      while (cursor < text.length && /[A-Za-z0-9_$]/.test(text[cursor] ?? "")) cursor += 1;
      tokens.push({ kind: "word", value: text.slice(index, cursor) });
      index = cursor;
      continue;
    }
    tokens.push({ kind: "punct", value: ch });
    index += 1;
  }
  return tokens;
}

function findSequence(tokens: Token[], pattern: ReadonlyArray<string | null>): number {
  outer: for (let index = 0; index + pattern.length <= tokens.length; index += 1) {
    for (let offset = 0; offset < pattern.length; offset += 1) {
      const expected = pattern[offset];
      if (expected !== null && tokens[index + offset]?.value !== expected) continue outer;
    }
    return index;
  }
  return -1;
}

function braceEnd(tokens: Token[], openIndex: number): number {
  if (tokens[openIndex]?.value !== "{") return -1;
  let depth = 0;
  for (let index = openIndex; index < tokens.length; index += 1) {
    const value = tokens[index]?.value;
    if (value === "{") depth += 1;
    else if (value === "}") {
      depth -= 1;
      if (depth === 0) return index;
    }
  }
  return -1;
}

function splitTopLevel(tokens: Token[], start: number, end: number): Token[][] {
  const parts: Token[][] = [];
  let depth = 0;
  let partStart = start;
  for (let index = start; index < end; index += 1) {
    const value = tokens[index]?.value;
    if (value === "{" || value === "[" || value === "(") depth += 1;
    else if (value === "}" || value === "]" || value === ")") depth -= 1;
    else if (value === "," && depth === 0) {
      parts.push(tokens.slice(partStart, index));
      partStart = index + 1;
    }
  }
  if (partStart < end) parts.push(tokens.slice(partStart, end));
  return parts;
}

function integerOf(tokens: Token[]): number | null {
  const sign = tokens[0]?.value === "-" ? -1 : 1;
  const start = sign < 0 ? 1 : 0;
  const token = tokens[start];
  if (token === undefined || token.kind !== "number") return null;
  const value = Number.parseInt(token.value, 10);
  if (!Number.isFinite(value)) return null;
  return sign * value;
}

function lastName(tokens: Token[]): string | null {
  const values = tokens.filter((token) => token.kind === "word").map((token) => token.value);
  return values.length > 0 ? (values[values.length - 1] as string) : null;
}

function parseCppExitConstants(text: string): Map<string, number> {
  const tokens = tokenize(text);
  const marker = findSequence(tokens, ["namespace", "cli_exit", "{"]);
  const result = new Map<string, number>();
  if (marker < 0) return result;
  const end = braceEnd(tokens, marker + 2);
  if (end < 0) return result;
  let statement: Token[] = [];
  for (let index = marker + 3; index <= end; index += 1) {
    const token = tokens[index];
    if (token !== undefined && token.value !== ";") {
      statement.push(token);
      continue;
    }
    const prefix = findSequence(statement, ["constexpr", "int"]);
    if (prefix >= 0 && statement[prefix + 2]?.kind === "word" && statement[prefix + 3]?.value === "=") {
      const value = integerOf(statement.slice(prefix + 4));
      if (value !== null) result.set(statement[prefix + 2]?.value as string, value);
    }
    statement = [];
  }
  return result;
}

function parseCppTable(text: string): Map<number, number> {
  const tokens = tokenize(text);
  const marker = findSequence(tokens, ["kErrorCodeTable", "[", "]", "=", "{"]);
  const result = new Map<number, number>();
  if (marker < 0) return result;
  const end = braceEnd(tokens, marker + 4);
  if (end < 0) return result;
  const exts = parseCppExitConstants(text);
  for (const part of splitTopLevel(tokens, marker + 5, end)) {
    if (part[0]?.value !== "{" || part[part.length - 1]?.value !== "}") continue;
    const inner = splitTopLevel(part, 1, part.length - 1);
    if (inner.length < 4) continue;
    const numeric = integerOf(inner[1] ?? []);
    if (numeric === null) continue;
    const exitToken = inner[3] ?? [];
    const exitName = lastName(exitToken);
    const direct = integerOf(exitToken);
    const exit = direct !== null ? direct : exitName === null ? null : exts.get(exitName) ?? null;
    if (exit !== null) result.set(numeric, exit);
  }
  return result;
}

function objectOpen(tokens: Token[], name: string): number {
  const start = tokens.findIndex((token) => token.value === name);
  if (start < 0) return -1;
  for (let index = start + 1; index < tokens.length; index += 1) {
    if (tokens[index]?.value === "{") return index;
    if (tokens[index]?.value === ";") return -1;
  }
  return -1;
}

function parseNamedNumbers(tokens: Token[], name: string): Map<string, number> {
  const result = new Map<string, number>();
  const open = objectOpen(tokens, name);
  const end = braceEnd(tokens, open);
  if (end < 0) return result;
  for (const part of splitTopLevel(tokens, open + 1, end)) {
    const colon = part.findIndex((token) => token.value === ":");
    if (colon < 0) continue;
    const keyTokens = part.slice(0, colon);
    let key: string | null = null;
    if (keyTokens[0]?.value === "[" && keyTokens[keyTokens.length - 1]?.value === "]") {
      const numeric = integerOf(keyTokens.slice(1, -1));
      if (numeric !== null) key = String(numeric);
    } else if (keyTokens.length === 1) {
      const token = keyTokens[0];
      if (token !== undefined && (token.kind === "number" || token.kind === "string" || token.kind === "word")) key = token.value;
    }
    const value = integerOf(part.slice(colon + 1)) ?? parseExitAlias(part.slice(colon + 1), tokens);
    if (key !== null && value !== null) result.set(key, value);
  }
  return result;
}

function parseExitAlias(valueTokens: Token[], tokens: Token[]): number | null {
  const name = lastName(valueTokens);
  if (name === null) return null;
  const exits = parseNamedNumbers(tokens, "ExitCode");
  return exits.get(name) ?? null;
}

function findConstValue(tokens: Token[], marker: ReadonlyArray<string | null>): string | number | null {
  const start = findSequence(tokens, marker);
  if (start < 0) return null;
  const token = tokens[start + marker.length];
  if (token === undefined) return null;
  if (token.kind === "number") return integerOf([token]);
  if (token.kind === "string") return token.value;
  return null;
}

function findMemberValue(tokens: Token[], member: ReadonlyArray<string>): string | number | null {
  const pattern: Array<string | null> = [];
  for (const part of member) {
    if (pattern.length > 0) pattern.push(".");
    pattern.push(part);
  }
  pattern.push("=");
  const start = findSequence(tokens, pattern);
  if (start < 0) return null;
  const token = tokens[start + pattern.length];
  if (token === undefined) return null;
  if (token.kind === "number") return integerOf([token]);
  if (token.kind === "string") return token.value;
  return null;
}

function readText(root: string, relative: string): string {
  return decodeUtf8Strict(readBytes(path.join(root, ...relative.split("/"))));
}

function loadJson(root: string, relative: string): Record<string, unknown> {
  const parsed: unknown = JSON.parse(readText(root, relative));
  if (parsed === null || typeof parsed !== "object" || Array.isArray(parsed)) {
    throw new Error(relative + ": expected a JSON object");
  }
  return parsed as Record<string, unknown>;
}

function numericMap(doc: Record<string, unknown>, relative: string): Map<number, number> {
  const result = new Map<number, number>();
  for (const [key, value] of Object.entries(doc)) {
    if (!/^-?\d+$/.test(key) || typeof value !== "number" || !Number.isFinite(value)) continue;
    const numeric = Number.parseInt(key, 10);
    if (Number.isFinite(numeric)) result.set(numeric, value);
  }
  if (result.size === 0) throw new Error(relative + ": no numeric error-code entries");
  return result;
}

function expectEqual(errors: Diagnostics, label: string, actual: unknown, expected: unknown): void {
  if (actual !== expected) errors.push(label + ": " + String(actual) + " != " + String(expected));
}

function check(root: string): Diagnostics {
  const errors: Diagnostics = [];
  const cppTable = parseCppTable(readText(root, CPP_ERROR_TABLE));
  const cliErrors = tokenize(readText(root, CLI_ERRORS));
  const cliCodes = parseNamedNumbers(cliErrors, "GCP_EXIT_CODES");
  const fixtureCodes = numericMap(loadJson(root, FIXTURE_ERRORS), FIXTURE_ERRORS);
  if (cppTable.size === 0) errors.push(CPP_ERROR_TABLE + ": empty kErrorCodeTable");
  if (cliCodes.size === 0) errors.push(CLI_ERRORS + ": empty GCP_EXIT_CODES");
  for (const [code, exit] of cppTable) {
    if (!cliCodes.has(String(code))) errors.push("error-code " + code + ": missing in " + CLI_ERRORS);
    else expectEqual(errors, "error-code " + code + " CLI exit", cliCodes.get(String(code)), exit);
    if (!fixtureCodes.has(code)) errors.push("error-code " + code + ": missing in " + FIXTURE_ERRORS);
    else expectEqual(errors, "error-code " + code + " fixture exit", fixtureCodes.get(code), exit);
  }
  for (const [key, exit] of cliCodes) {
    const code = Number.parseInt(key, 10);
    if (code >= 0) {
      if (!cppTable.has(code)) errors.push("error-code " + code + ": not in C++ kErrorCodeTable");
      else expectEqual(errors, "error-code " + code + " CLI exit", exit, cppTable.get(code));
    }
    if (!fixtureCodes.has(code)) errors.push("error-code " + code + ": missing in " + FIXTURE_ERRORS);
    else expectEqual(errors, "error-code " + code + " fixture exit", fixtureCodes.get(code), exit);
  }
  for (const [code, exit] of fixtureCodes) {
    if (code >= 0) {
      if (!cppTable.has(code)) errors.push("error-code " + code + ": not in C++ kErrorCodeTable");
      else expectEqual(errors, "error-code " + code + " fixture exit", exit, cppTable.get(code));
    }
    if (!cliCodes.has(String(code))) errors.push("error-code " + code + ": missing in " + CLI_ERRORS);
    else expectEqual(errors, "error-code " + code + " CLI exit", cliCodes.get(String(code)), exit);
  }

  const envelope = findConstValue(tokenize(readText(root, CPP_ENVELOPE)), ["constexpr", "int", "kEnvelopeVersion", "="]);
  const gcpVersion = findConstValue(tokenize(readText(root, CLI_PROTOCOL_VERSION)), ["export", "const", "PROTOCOL_VERSION", "="]);
  const ipcProtocol = findConstValue(tokenize(readText(root, CLI_INSTANCES)), ["export", "const", "NATIVE_IPC_PROTOCOL", "="]);
  const cppIpcProtocol = findMemberValue(tokenize(readText(root, CPP_ENDPOINT)), ["record", "endpoints", "ipc", "protocol"]);
  const cppIpcVersion = findMemberValue(tokenize(readText(root, CPP_ENDPOINT)), ["record", "endpoints", "ipc", "version"]);
  const fixtureProtocol = loadJson(root, FIXTURE_PROTOCOL);
  const fixtureEnvelope = fixtureProtocol.envelope_version;
  const fixtureHandshake = fixtureProtocol.handshake_protocol_version;
  if (typeof envelope !== "number") errors.push(CPP_ENVELOPE + ": missing kEnvelopeVersion");
  else {
    expectEqual(errors, "envelope version CLI", gcpVersion, envelope);
    expectEqual(errors, "envelope version fixture", fixtureEnvelope, envelope);
    expectEqual(errors, "handshake version fixture", String(fixtureHandshake), String(envelope));
  }
  if (typeof ipcProtocol !== "string") errors.push(CLI_INSTANCES + ": missing NATIVE_IPC_PROTOCOL");
  else {
    expectEqual(errors, "IPC protocol fixture", fixtureProtocol.cli_ipc_protocol, ipcProtocol);
    expectEqual(errors, "IPC protocol C++", cppIpcProtocol, fixtureProtocol.ipc_protocol);
    expectEqual(errors, "IPC version C++", cppIpcVersion, fixtureProtocol.ipc_version);
  }
  return errors;
}

function write(root: string, relative: string, text: string): void {
  const target = path.join(root, ...relative.split("/"));
  fs.mkdirSync(path.dirname(target), { recursive: true });
  fs.writeFileSync(target, text, "utf8");
}

function sampleRoot(dir: string): string {
  write(dir, CPP_ERROR_TABLE, [
    "namespace godot_autopilot { namespace util {",
    "namespace cli_exit { constexpr int success = 0; constexpr int tool_failure = 1; constexpr int transport = 2; }",
    "inline constexpr ErrorCodeEntry kErrorCodeTable[] = {",
    " {ErrorCode::none, 0, \"none\", cli_exit::success},",
    " {ErrorCode::internal_error, 1, \"internal_error\", cli_exit::tool_failure},",
    " {ErrorCode::unsupported_version, 6, \"unsupported_version\", cli_exit::transport},",
    "}; } }",
  ].join("\n"));
  write(dir, CPP_ENVELOPE, "namespace gcp { constexpr int kEnvelopeVersion = 1; }");
  write(dir, CPP_ENDPOINT, "record.endpoints.ipc.protocol = \"gcp-native\"; record.endpoints.ipc.version = 1;");
  write(dir, CLI_ERRORS, [
    "export const ExitCode = { Success: 0, ToolFailure: 1, Transport: 2 } as const;",
    "export const GCP_EXIT_CODES: Readonly<Record<number, number>> = {",
    "  0: ExitCode.Success,",
    "  1: ExitCode.ToolFailure,",
    "  6: ExitCode.Transport,",
    "  [-32000]: ExitCode.ToolFailure,",
    "};",
  ].join("\n"));
  write(dir, CLI_PROTOCOL_VERSION, "export const PROTOCOL_VERSION = 1;");
  write(dir, CLI_INSTANCES, "export const NATIVE_IPC_PROTOCOL = \"gda-ipc-v1\";");
  write(dir, FIXTURE_ERRORS, JSON.stringify({ "0": 0, "1": 1, "6": 2, "-32000": 1 }));
  write(dir, FIXTURE_PROTOCOL, JSON.stringify({
    envelope_version: 1,
    handshake_protocol_version: "1",
    ipc_protocol: "gcp-native",
    ipc_version: 1,
    cli_ipc_protocol: "gda-ipc-v1",
  }));
  return dir;
}

function selfTest(): number {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), "gda-cross-language-guard-"));
  try {
    const good = sampleRoot(path.join(temp, "good"));
    if (check(good).length !== 0) {
      console.error("self-test FAIL: clean sample reported violations");
      return 1;
    }
    const badCode = sampleRoot(path.join(temp, "bad-code"));
    const errorsPath = path.join(badCode, ...CLI_ERRORS.split("/"));
    fs.writeFileSync(errorsPath, fs.readFileSync(errorsPath, "utf8").replace("6: ExitCode.Transport", "6: ExitCode.ToolFailure"), "utf8");
    if (!check(badCode).some((message) => message.includes("error-code 6 CLI exit"))) {
      console.error("self-test FAIL: CLI exit drift not detected");
      return 1;
    }
    const badProtocol = sampleRoot(path.join(temp, "bad-protocol"));
    const protocolPath = path.join(badProtocol, ...FIXTURE_PROTOCOL.split("/"));
    const protocol = JSON.parse(fs.readFileSync(protocolPath, "utf8")) as Record<string, unknown>;
    protocol.envelope_version = 2;
    fs.writeFileSync(protocolPath, JSON.stringify(protocol), "utf8");
    if (!check(badProtocol).some((message) => message.includes("envelope version fixture"))) {
      console.error("self-test FAIL: envelope version drift not detected");
      return 1;
    }
    console.log("cross-language-contract-guard self-test OK");
    return 0;
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
}

function main(): number {
  const args = process.argv.slice(2);
  if (args.includes("--self-test")) return selfTest();
  const rootIndex = args.indexOf("--root");
  const root = rootIndex >= 0 ? path.resolve(args[rootIndex + 1] ?? ROOT) : ROOT;
  try {
    const errors = check(root);
    if (errors.length > 0) {
      for (const error of errors) console.error("cross-language-contract-guard: " + error);
      return 1;
    }
    console.log("cross-language-contract-guard: error maps and protocol versions aligned");
    return 0;
  } catch (error) {
    console.error("cross-language-contract-guard: " + (error as Error).message);
    return 2;
  }
}

process.exitCode = main();
