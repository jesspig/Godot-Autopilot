import fs from "node:fs";
import os from "node:os";
import path from "node:path";

import { ROOT, decodeUtf8Strict, readBytes } from "./guard_support";

type Diagnostics = string[];

const REQUEST = "src/cli/services/gcp/request.cpp";
const NET = "src/cli/platform/net_posix.cpp";
const CACHE = "src/cli/services/store/cache.cpp";
const CACHE_HPP = "src/cli/services/store/cache.hpp";
const PLUGIN_INSTALL = "src/cli/app/commands/plugin_install.cpp";

function readText(root: string, relative: string): string {
  return decodeUtf8Strict(readBytes(path.join(root, ...relative.split("/"))));
}

function writeText(root: string, relative: string, text: string): void {
  const target = path.join(root, ...relative.split("/"));
  fs.mkdirSync(path.dirname(target), { recursive: true });
  fs.writeFileSync(target, text, "utf8");
}

function check(root: string): Diagnostics {
  const errors: Diagnostics = [];
  const request = readText(root, REQUEST);
  const net = readText(root, NET);
  const cache = readText(root, CACHE);
  const cacheHeader = readText(root, CACHE_HPP);
  const install = readText(root, PLUGIN_INSTALL);
  if (/mt19937|random_device/.test(request)) errors.push(REQUEST + ": traceparent still uses a non-cryptographic engine");
  if (!/crypto_random_bytes/.test(request)) errors.push(REQUEST + ": no cryptographic random source");
  if (!/runtime_error/.test(request)) errors.push(REQUEST + ": random source failure is not surfaced");
  if (!/connect_start/.test(net) || !/remaining|spent/.test(net)) errors.push(NET + ": connect timeout does not subtract the first attempt");
  if (!/EAGAIN/.test(net) || !/EWOULDBLOCK/.test(net)) errors.push(NET + ": recv does not handle non-blocking reads");
  if (!/LockOutcome::Acquired/.test(cache) || !/lock_release/.test(cache)) errors.push(CACHE + ": clean_cache is not guarded by the cache lock");
  if (!/file_size/.test(cache)) errors.push(CACHE + ": byte count does not use binary file size");
  if (!/result.error/.test(cache) || !/std::string error;/.test(cacheHeader)) errors.push(CACHE + ": lock failure has no diagnostic result");
  if (/error == 0 && response.error_message.empty/.test(request)) errors.push(REQUEST + ": response failure still depends on non-contract fields");
  if (!/status == "ok" || response.status == "pending"/.test(request)) errors.push(REQUEST + ": response status is not classified by contract");
  if (!/offline cannot be combined/.test(install)) errors.push(PLUGIN_INSTALL + ": offline/online conflict is silently accepted");
  return errors;
}

function sample(root: string): string {
  writeText(root, REQUEST, [
    `std::uint64_t random_u64() {`,
    `  if (!crypto_random_bytes(&value, sizeof(value))) throw std::runtime_error("random");`,
    `  return value;`,
    `}`,
    `bool response_failed(const Response& response, std::string& message) {`,
    `  if (response.status == "ok" || response.status == "pending") return false;`,
    `  return true;`,
    `}`,
  ].join(String.fromCharCode(10)));
  writeText(root, NET, [
    `const auto connect_start = std::chrono::steady_clock::now();`,
    `const int remaining = timeout_millis - static_cast<int>(spent);`,
    `if (code == EAGAIN || code == EWOULDBLOCK) return timeout;`
  ].join(String.fromCharCode(10)));
  writeText(root, CACHE, [
    `if (lock.outcome != LockOutcome::Acquired) {`,
    `  result.error = "busy";`,
    `  return result;`,
    `}`,
    `const std::uintmax_t file_bytes = std::filesystem::file_size(full, size_error);`,
    `lock_release(lock_path);`
  ].join(String.fromCharCode(10)));
  writeText(root, CACHE_HPP, `std::string error;`);
  writeText(root, PLUGIN_INSTALL, `return report_failure(context, "--offline cannot be combined with --source online");`);
  return root;
}

function selfTest(): number {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), "gda-cli-reliability-guard-"));
  try {
    const good = sample(path.join(temp, "good"));
    if (check(good).length !== 0) {
      console.error("self-test FAIL: clean sample reported violations");
      return 1;
    }
    const cases: Array<[string, string, string, string]> = [
      ["engine", REQUEST, `mt19937`, "non-cryptographic engine"],
      ["connect", NET, `const int remaining = timeout_millis;`, "first attempt"],
      ["recv", NET, `if (code == EINTR) continue;`, "non-blocking reads"],
      ["bytes", CACHE, `bytes += static_cast<double>(text.size());`, "binary file size"],
      ["status", REQUEST, `if (response.error == 0 && response.error_message.empty()) return false;`, "contract"],
      ["offline", PLUGIN_INSTALL, `if (offline) source = "cache";`, "silently accepted"],
    ];
    for (const [name, file, text, marker] of cases) {
      const dir = sample(path.join(temp, name));
      writeText(dir, file, text);
      if (!check(dir).some((message) => message.includes(marker))) {
        console.error("self-test FAIL: " + name + " drift not detected");
        return 1;
      }
    }
    console.log("cli-reliability-guard self-test OK");
    return 0;
  } finally {
    fs.rmSync(temp, { recursive: true, force: true });
  }
}

function main(): number {
  const args = process.argv.slice(2);
  if (args.includes("--self-test")) return selfTest();
  const index = args.indexOf("--root");
  const root = index >= 0 ? path.resolve(args[index + 1] ?? ROOT) : ROOT;
  try {
    const errors = check(root);
    if (errors.length > 0) {
      for (const error of errors) console.error("cli-reliability-guard: " + error);
      return 1;
    }
    console.log("cli-reliability-guard: CLI reliability contracts aligned");
    return 0;
  } catch (error) {
    console.error("cli-reliability-guard: " + (error as Error).message);
    return 2;
  }
}

process.exitCode = main();
