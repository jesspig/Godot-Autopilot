import { afterEach, beforeEach, expect, test } from "bun:test";
import { createHash, generateKeyPairSync, sign, type KeyObject } from "node:crypto";
import fs from "node:fs";
import path from "node:path";

import { cacheAssetPath, verifySignedCachedAsset, writeManifest, type CacheManifest } from "../src/cache";
import { cliUpdateBinaryName, updateCli } from "../src/update";
import { MANIFEST_HEADER } from "../src/trust";

let tmp: string;
let previousHome: string | undefined;
const generated = generateKeyPairSync("ed25519");
const privateKey = generated.privateKey;
const otherKey = generateKeyPairSync("ed25519").privateKey;

const keyId = "gda-update-test";
const trustFile = path.join(process.cwd(), "cli", "assets", "trust", "keys.json");
let previousTrust: string | undefined;

beforeEach(() => {
  const base = process.env.GDA_TEST_TMPDIR ?? path.join(process.cwd(), "build", "cli-test-tmp");
  fs.mkdirSync(base, { recursive: true });
  tmp = fs.mkdtempSync(path.join(base, "gda-update-trust-"));
  previousHome = process.env.GODOT_AUTOPILOT_HOME;
  process.env.GODOT_AUTOPILOT_HOME = tmp;
  previousTrust = fs.readFileSync(trustFile, "utf8");
  const doc = JSON.parse(previousTrust);
  const encoded = generated.publicKey.export({ type: "spki", format: "der" }).toString("base64");
  doc.keys = [{ key_id: keyId, status: "active", public_key_base64: encoded }];
  doc.active_key_id = keyId;
  fs.writeFileSync(trustFile, JSON.stringify(doc, null, 2), "utf8");
});

afterEach(() => {
  if (previousHome === undefined) delete process.env.GODOT_AUTOPILOT_HOME;
  else process.env.GODOT_AUTOPILOT_HOME = previousHome;
  if (previousTrust !== undefined) fs.writeFileSync(trustFile, previousTrust, "utf8");
  fs.rmSync(tmp, { recursive: true, force: true });
});

function signedManifest(
  asset: string,
  digest: string,
  keyIdValue = keyId,
  key: KeyObject = privateKey,
) {
  const manifest = `# ${MANIFEST_HEADER} ${keyIdValue}
${digest}  ${asset}
`;
  return {
    key_id: keyIdValue,
    manifest_bytes: Buffer.from(manifest, "utf8").toString("base64"),
    signature: sign(null, Buffer.from(manifest, "utf8"), key).toString("base64"),
  };
}

function cliManifest(keyIdValue = keyId, key = privateKey): CacheManifest {
  const asset = "gda-9.9.9-linux-x64.tar.gz";
  const bytes = Buffer.from("fake-cli-binary");
  const digest = createHash("sha256").update(bytes).digest("hex");
  return {
    artifact: "cli",
    version: "9.9.9",
    source: "github",
    asset,
    sha256: digest,
    size: bytes.length,
    platform: "linux-x64",
    lang: "",
    fetched_at: "2026-12-02T00:00:00Z",
    builtin: false,
    ...signedManifest(asset, digest, keyIdValue, key),
  };
}

test("cliUpdateBinaryName appends .exe on Windows", () => {
  expect(cliUpdateBinaryName("win32")).toBe("gda.exe");
});

test("cliUpdateBinaryName keeps the extensionless name on POSIX", () => {
  expect(cliUpdateBinaryName("linux")).toBe("gda");
  expect(cliUpdateBinaryName("darwin")).toBe("gda");
});

test("签名缓存 CLI 清单可被验收", () => {
  const manifest = cliManifest();
  const assetPath = cacheAssetPath(manifest);
  fs.mkdirSync(path.dirname(assetPath), { recursive: true });
  fs.writeFileSync(assetPath, Buffer.from("fake-cli-binary"));
  writeManifest(manifest);
  const assetBytes = fs.readFileSync(assetPath);
  expect(createHash("sha256").update(assetBytes).digest("hex")).toBe(manifest.sha256);
  expect(verifySignedCachedAsset(manifest)).toBe(true);
});

test("无签名缓存 CLI 清单被拒绝", () => {
  const manifest = cliManifest();
  delete manifest.signature;
  delete manifest.manifest_bytes;
  delete manifest.key_id;
  writeManifest(manifest);
  expect(verifySignedCachedAsset(manifest)).toBe(false);
});

test("篡改摘要的缓存清单被拒绝", () => {
  const manifest = cliManifest();
  manifest.sha256 = "f".repeat(64);
  writeManifest(manifest);
  expect(verifySignedCachedAsset(manifest)).toBe(false);
});

test("错误 key 的缓存清单被拒绝", () => {
  const other = otherKey;
  const manifest = cliManifest(keyId, other as unknown as KeyObject);
  writeManifest(manifest);
  expect(verifySignedCachedAsset(manifest)).toBe(false);
});

test("未知 key id 的缓存清单被拒绝", () => {
  const manifest = cliManifest("gda-unknown-key");
  writeManifest(manifest);
  expect(verifySignedCachedAsset(manifest)).toBe(false);
});
