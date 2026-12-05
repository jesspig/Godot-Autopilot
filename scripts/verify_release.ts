import path from "node:path";
import { fileURLToPath } from "node:url";
import { createHash } from "node:crypto";
import fs from "node:fs";

const root = path.resolve(fileURLToPath(new URL("..", import.meta.url)));
const { verifySignedManifest } = await import(path.join(root, "cli", "src", "trust.ts"));

const [manifestPath, signaturePath, assetPath, asset] = process.argv.slice(2);
if (manifestPath === undefined || signaturePath === undefined || assetPath === undefined || asset === undefined) {
  console.error("usage: verify_release.ts <manifest> <signature> <asset> <asset-name>");
  process.exit(2);
}

try {
  const manifest = verifySignedManifest(fs.readFileSync(manifestPath), fs.readFileSync(signaturePath));
  const expected = manifest.entries.get(asset);
  if (expected === undefined) throw new Error(`${asset} is not listed in the signed manifest`);
  const actual = createHash("sha256").update(fs.readFileSync(assetPath)).digest("hex");
  if (actual !== expected) throw new Error(`checksum mismatch for ${asset}`);
  console.log(`verified ${asset} with key ${manifest.key_id}`);
} catch (error) {
  console.error(`verification failed: ${error instanceof Error ? error.message : String(error)}`);
  process.exit(1);
}
