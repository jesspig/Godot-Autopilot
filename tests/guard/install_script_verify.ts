import { createHash, generateKeyPairSync, sign } from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";

export interface VerifyFixtureOptions {
  tamperedAsset?: boolean;
  unsigned?: boolean;
  tamperedSignature?: boolean;
  wrongKey?: boolean;
}

export interface VerifyFixture {
  dir: string;
  assetName: string;
  manifest: string;
  signature: string;
  asset: string;
  keys: string;
}

export function createVerifyFixture(root: string, options: VerifyFixtureOptions = {}): VerifyFixture {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), "gda-install-guard-"));
  const keyId = options.wrongKey === true ? "gda-untrusted-key" : "gda-test-key";
  const { publicKey, privateKey } = generateKeyPairSync("ed25519");
  const other = generateKeyPairSync("ed25519");
  const assetName = "gda-0.9.9-linux-x64.tar.gz";
  const content = "gda bootstrap fixture\n";
  const digest = createHash("sha256").update(content).digest("hex");
  const manifest = `# gda-sig-v1 ${keyId}\n${digest}  ${assetName}\n`;
  const signature = sign(null, Buffer.from(manifest), options.wrongKey === true ? other.privateKey : privateKey);
  const asset = options.tamperedAsset === true ? "tampered\n" : content;
  const keys = JSON.stringify({
    schema_version: 1,
    header: "gda-sig-v1",
    active_key_id: "gda-test-key",
    keys: [{ key_id: "gda-test-key", status: "active", public_key_base64: publicKey.export({ format: "der", type: "spki" }).toString("base64") }],
  });
  fs.writeFileSync(path.join(dir, "sha256sums.txt"), manifest, "utf8");
  if (options.unsigned !== true) {
    fs.writeFileSync(path.join(dir, "sha256sums.txt.sig"), options.tamperedSignature === true ? Buffer.from("bad-signature") : signature);
  }
  fs.writeFileSync(path.join(dir, assetName), asset, "utf8");
  fs.writeFileSync(path.join(dir, "keys.json"), keys, "utf8");
  void root;
  return { dir, assetName, manifest, signature: signature.toString("base64"), asset, keys };
}

export function runVerifier(root: string, options: VerifyFixtureOptions = {}, envKeys: string | null = null): { code: number; stdout: string; stderr: string } {
  const fixture = createVerifyFixture(root, options);
  const env = { ...process.env, GDA_TRUST_KEYS_FILE: envKeys ?? path.join(fixture.dir, "keys.json") };
  delete env.GDA_TEST_UNAME_S;
  delete env.GDA_TEST_UNAME_M;
  const result = Bun.spawnSync({
    cmd: [process.execPath, path.join(root, "scripts", "verify_release.ts"), path.join(fixture.dir, "sha256sums.txt"), path.join(fixture.dir, "sha256sums.txt.sig"), path.join(fixture.dir, fixture.assetName), fixture.assetName],
    cwd: root,
    env,
    stdout: "pipe",
    stderr: "pipe",
  });
  return { code: result.exitCode, stdout: result.stdout.toString(), stderr: result.stderr.toString() };
}
