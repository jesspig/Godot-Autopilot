import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import { ROOT } from "./guard_support";

const FIXTURE_NAMES: ReadonlyArray<string> = [
  "auth_request.json",
  "auth_response.json",
  "auth_reject.json",
  "call_start.json",
  "result_ok.json",
  "result_error.json",
  "catalog_entry.json",
  "error_codes.json",
  "protocol.json",
];

type Doc = Record<string, unknown>;

function walk(dir: string, suffix: string): string[] {
  if (!fs.existsSync(dir)) return [];
  const out: string[] = [];
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const full = path.join(dir, entry.name);
    if (entry.isDirectory()) out.push(...walk(full, suffix));
    else if (entry.isFile() && full.endsWith(suffix)) out.push(full);
  }
  return out;
}

function readDoc(file: string): Doc {
  return JSON.parse(fs.readFileSync(file, "utf8")) as Doc;
}

function field(doc: Doc, key: string): unknown {
  return doc[key];
}

function numeric(doc: Doc, key: string): number {
  const value = doc[key];
  if (typeof value !== "number" || !Number.isFinite(value)) {
    throw new Error("fixture field is not numeric: " + key);
  }
  return value;
}

function text(doc: Doc, key: string): string {
  const value = doc[key];
  if (typeof value !== "string" || value === "") {
    throw new Error("fixture field is not a non-empty string: " + key);
  }
  return value;
}

function check(root: string): string[] {
  const errors: string[] = [];
  const fixtureDir = path.join(root, "tests", "contract", "fixtures");
  const cppFiles = walk(path.join(root, "tests"), ".cpp");
  const tsFiles = walk(path.join(root, "tests", "cli"), ".cpp");
  const docs = new Map<string, Doc>();
  for (const name of FIXTURE_NAMES) {
    const file = path.join(fixtureDir, name);
    if (!fs.existsSync(file)) {
      errors.push(name + ": fixture file is missing");
      continue;
    }
    let doc: Doc;
    try {
      doc = readDoc(file);
    } catch (error) {
      errors.push(name + ": invalid JSON (" + (error as Error).message + ")");
      continue;
    }
    docs.set(name, doc);
    const cppConsumers = cppFiles.filter((file) => fs.readFileSync(file, "utf8").includes(name)).length;
    const tsConsumers = tsFiles.filter((file) => fs.readFileSync(file, "utf8").includes(name)).length;
    if (cppConsumers === 0) errors.push(name + ": no C++ test consumes this fixture");
    if (tsConsumers === 0) errors.push(name + ": no CLI test consumes this fixture");
  }

  const required = ["auth_request.json", "auth_response.json", "auth_reject.json", "call_start.json", "result_ok.json", "result_error.json", "catalog_entry.json", "error_codes.json", "protocol.json"];
  if (required.some((name) => !docs.has(name))) return errors;
  const protocol = docs.get("protocol.json") as Doc;
  const callStart = docs.get("call_start.json") as Doc;
  const resultOk = docs.get("result_ok.json") as Doc;
  const resultError = docs.get("result_error.json") as Doc;
  const authRequest = docs.get("auth_request.json") as Doc;
  const authResponse = docs.get("auth_response.json") as Doc;
  const catalog = docs.get("catalog_entry.json") as Doc;
  const codes = docs.get("error_codes.json") as Doc;

  try {
    const version = numeric(protocol, "envelope_version");
    for (const [name, doc] of [["auth_request.json", authRequest], ["auth_response.json", authResponse], ["call_start.json", callStart], ["result_ok.json", resultOk], ["result_error.json", resultError]]) {
      if (numeric(doc as Doc, "v") !== version) errors.push(name + ": envelope version differs from protocol.json");
    }
    if (text(resultOk, "request_id") !== text(callStart, "id")) errors.push("result_ok.json: request_id differs from call_start.json id");
    if (text(resultOk, "instance_id") !== text(callStart, "instance_id")) errors.push("result_ok.json: instance_id differs from call_start.json");
    if (numeric(resultOk, "error") !== 0 || text(resultOk, "status") !== "ok") errors.push("result_ok.json: status or error is not ok");
    if (text(resultError, "status") !== "error") errors.push("result_error.json: status is not error");
    const errorCode = numeric(resultError, "error");
    const protocolCodes = field(protocol, "error_codes");
    if (protocolCodes === null || typeof protocolCodes !== "object") errors.push("protocol.json: error_codes is missing");
    else if ((protocolCodes as Doc).confirmation_required !== errorCode) errors.push("result_error.json: error differs from protocol.json confirmation_required");
    if (codes[String(errorCode)] === undefined) errors.push("error_codes.json: missing code " + String(errorCode));
    if (text(authResponse, "status") !== "ok" || numeric(authResponse, "error") !== 0) errors.push("auth_response.json: status or error is not ok");
    if (text(authRequest, "kind") !== "auth") errors.push("auth_request.json: kind is not auth");
    const authParams = field(authRequest, "params");
    if (authParams === null || typeof authParams !== "object" || (authParams as Doc).gda_token === undefined) errors.push("auth_request.json: gda_token is missing");
    if (text(catalog, "name") === "") errors.push("catalog_entry.json: name is empty");
  } catch (error) {
    errors.push("cross-fixture check failed: " + (error as Error).message);
  }
  return errors;
}

function negativeSample(): boolean {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), "gda-fixture-guard-"));
  try {
    const fixtureDir = path.join(temp, "tests", "contract", "fixtures");
    fs.mkdirSync(fixtureDir, { recursive: true });
    for (const name of FIXTURE_NAMES) {
      fs.copyFileSync(path.join(ROOT, "tests", "contract", "fixtures", name), path.join(fixtureDir, name));
    }
    const protocolPath = path.join(fixtureDir, "protocol.json");
    const protocol = readDoc(protocolPath);
    protocol.envelope_version = 99;
    fs.writeFileSync(protocolPath, JSON.stringify(protocol), "utf8");
    const okPath = path.join(fixtureDir, "result_ok.json");
    const okDoc = readDoc(okPath);
    okDoc.status = "error";
    fs.writeFileSync(okPath, JSON.stringify(okDoc), "utf8");
    const codesPath = path.join(fixtureDir, "error_codes.json");
    const codesDoc = readDoc(codesPath);
    for (const key of Object.keys(codesDoc)) delete codesDoc[key];
    fs.writeFileSync(codesPath, JSON.stringify(codesDoc), "utf8");

    fs.mkdirSync(path.join(temp, "tests", "unit"), { recursive: true });
    fs.writeFileSync(path.join(temp, "tests", "unit", "cpp_consumer.cpp"), "const char *fixture = \"other.json\";\n", "utf8");
    fs.mkdirSync(path.join(temp, "cli", "tests"), { recursive: true });
    fs.mkdirSync(path.join(temp, "tests", "cli", "contract"), { recursive: true });
  fs.writeFileSync(path.join(temp, "tests", "cli", "contract", "ts_consumer.cpp"), "const char *fixture = \"other.json\";\n", "utf8");
    const errors = check(temp);
    const expected = [
      "protocol.json: no C++ test consumes this fixture",
      "protocol.json: no CLI test consumes this fixture",
      "call_start.json: envelope version differs from protocol.json",
      "result_ok.json: status or error is not ok",
    ];
    for (const item of expected) {
      if (!errors.some((error) => error.includes(item))) {
        console.error("negative sample missed: " + item);
        return false;
      }
    }
    if (check(ROOT).length !== 0) {
      console.error("real fixtures failed during self-test");
      return false;
    }
    console.log("self-test: fixture mutation failed both consumers -> OK");
    return true;
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
}

function main(): number {
  const argv = process.argv.slice(2);
  if (argv.includes("--self-test")) return negativeSample() ? 0 : 1;
  const rootIndex = argv.indexOf("--root");
  const root = rootIndex >= 0 ? path.resolve(argv[rootIndex + 1] ?? ROOT) : ROOT;
  const errors = check(root);
  if (errors.length !== 0) {
    for (const error of errors) console.error("contract-fixture-guard: " + error);
    return 1;
  }
  console.log("contract-fixture-guard: " + FIXTURE_NAMES.length + " fixtures shared by C++ and CLI; cross fields aligned");
  return 0;
}

process.exit(main());