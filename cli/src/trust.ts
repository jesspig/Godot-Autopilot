
import fs from "node:fs";
import path from "node:path";
import { createHash, createPublicKey, verify as verifySignature } from "node:crypto";

import { CliError, ExitCode } from "./errors";

export const MANIFEST_HEADER = "gda-sig-v1";
export const MANIFEST_FILE = "sha256sums.txt";
export const SIGNATURE_FILE = "sha256sums.txt.sig";

interface TrustedKeyEntry {
  key_id: string;
  status: string;
  public_key_base64: string;
}

interface TrustDocument {
  schema_version: number;
  header: string;
  active_key_id: string;
  keys: TrustedKeyEntry[];
}

export interface SignedManifest {
  key_id: string;
  entries: Map<string, string>;
  bytes: Uint8Array;
}

export interface VerifyOptions {
  keys?: readonly string[];
}

export class TrustError extends CliError {
  constructor(message: string, reason: string, suggestion?: string) {
    super(ExitCode.Transport, message, suggestion, { trust_reason: reason });
    this.name = "TrustError";
  }
}

const defaultTrust: TrustDocument = {
  schema_version: 1,
  header: "gda-sig-v1",
  active_key_id: "",
  keys: [],
};

function loadTrustDocument(): TrustDocument {
  const keysPath = process.env.GDA_TRUST_KEYS_FILE ?? path.join(import.meta.dir, "..", "assets", "trust", "keys.json");
  try {
    const parsed = JSON.parse(fs.readFileSync(keysPath, "utf8")) as TrustDocument;
    if (parsed.schema_version === 1 && Array.isArray(parsed.keys)) return parsed;
  } catch {
  }
  return defaultTrust;
}

export function trustedKeyIds(): string[] {
  return loadTrustDocument().keys.filter((k) => k.status !== "placeholder" && k.key_id !== "").map((k) => k.key_id);
}

export function activeKeyId(): string {
  return loadTrustDocument().active_key_id;
}

export function parseSignedManifest(bytes: Uint8Array): SignedManifest {
  const text = Buffer.from(bytes).toString("utf8");
  const lines = text.split(/\r?\n/);
  let keyId = "";
  const entries = new Map<string, string>();
  let sawHeader = false;
  for (const line of lines) {
    const trimmed = line.trim();
    if (trimmed === "") continue;
    if (!sawHeader) {
      const match = trimmed.match(/^#?\s*(gda-sig-v1)\s+([A-Za-z0-9._-]+)\s*$/);
      if (match === null) throw new Error("signed manifest is missing the key id header");
      keyId = match[2] ?? "";
      sawHeader = true;
      continue;
    }
    if (trimmed.startsWith("#")) continue;
    const parts = trimmed.split(/\s+/);
    if (parts.length < 2) throw new Error("signed manifest has a malformed digest line");
    const digest = (parts[0] ?? "").toLowerCase();
    const asset = parts.slice(1).join(" ");
    if (!/^[0-9a-f]{64}$/.test(digest)) throw new Error("signed manifest has an invalid sha256 digest");
    if (asset === "" || entries.has(asset)) throw new Error("signed manifest has duplicate or invalid asset names");
    entries.set(asset, digest);
  }
  if (!sawHeader || keyId === "" || entries.size === 0) {
    throw new Error("signed manifest is missing required content");
  }
  return { key_id: keyId, entries, bytes };
}

export function verifySignedManifest(
  manifestBytes: Uint8Array,
  signature: Uint8Array,
  options: VerifyOptions = {},
): SignedManifest {
  const keys = options.keys ?? trustedKeyIds();
  const keyById = new Map(loadTrustDocument().keys.filter((k) => k.status !== "placeholder").map((k) => [k.key_id, k.public_key_base64]));
  let manifest: SignedManifest;
  try {
    manifest = parseSignedManifest(manifestBytes);
  } catch (error) {
    throw new TrustError(error instanceof Error ? error.message : String(error), "bad_manifest");
  }
  if (!keys.includes(manifest.key_id)) {
    throw new TrustError(
      "unknown manifest signing key id",
      "unknown_key",
      "Install a CLI build that trusts this key, or use a manifest signed by a trusted key.",
    );
  }
  const encodedKey = keyById.get(manifest.key_id);
  if (encodedKey === undefined) {
    throw new TrustError("trusted key is not available", "unknown_key");
  }
  let valid = false;
  try {
    const der = Buffer.from(encodedKey.replace(/[\r\n\s]/g, ""), "base64");
    const publicKey = createPublicKey({ key: der, format: "der", type: "spki" });
    valid = verifySignature(null, Buffer.from(manifestBytes), publicKey, Buffer.from(signature));
  } catch {
    valid = false;
  }
  if (!valid) throw new TrustError("manifest signature verification failed", "bad_signature");
  return manifest;
}

export function verifyAssetDigest(filePath: string, manifest: SignedManifest, asset: string): void {
  const expected = manifest.entries.get(asset);
  if (expected === undefined) {
    throw new TrustError(`${asset} is not listed in the signed manifest`, "missing_asset");
  }
  const actual = createHash("sha256").update(fs.readFileSync(filePath)).digest("hex");
  if (actual !== expected) {
    throw new TrustError(`checksum mismatch for ${asset}`, "bad_digest");
  }
}

export function verifyAssetBytes(bytes: Uint8Array, manifest: SignedManifest, asset: string): void {
  const expected = manifest.entries.get(asset);
  if (expected === undefined) {
    throw new TrustError(`${asset} is not listed in the signed manifest`, "missing_asset");
  }
  const actual = createHash("sha256").update(Buffer.from(bytes)).digest("hex");
  if (actual !== expected) {
    throw new TrustError(`checksum mismatch for ${asset}`, "bad_digest");
  }
}