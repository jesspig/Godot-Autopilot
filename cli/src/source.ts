import fs from "node:fs";
import path from "node:path";

import { CliError, ExitCode } from "./errors";
import {
  MANIFEST_FILE,
  SIGNATURE_FILE,
  TrustError,
  verifyAssetBytes,
  verifySignedManifest,
} from "./trust";

export type AssetSourceName = "github";

export interface AssetSource {
  name: AssetSourceName;
  base: string;
}

export interface DownloadedAsset {
  path: string;
  source: AssetSourceName;
}

const DEFAULT_GITHUB_BASE = "https://github.com/jesspig/Godot-Autopilot/releases";

export function assetSources(): AssetSource[] {
  return [{ name: "github", base: process.env.GDA_GITHUB_BASE ?? DEFAULT_GITHUB_BASE }];
}

export function assetTags(version: string): string[] {
  const normalized = version.trim().replace(/^v/, "");
  if (normalized === "") return [];
  return [`v${normalized}`, normalized];
}

export function assetUrl(base: string, tag: string, asset: string): string {
  return `${base.replace(/\/+$/, "")}/download/${tag}/${asset}`;
}

async function fetchBytes(url: string, timeoutMs: number): Promise<Uint8Array> {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), timeoutMs);
  try {
    const response = await fetch(url, { signal: controller.signal });
    if (!response.ok) throw new Error(`HTTP ${response.status}`);
    return new Uint8Array(await response.arrayBuffer());
  } finally {
    clearTimeout(timer);
  }
}

async function fetchSignedManifest(base: string, tag: string, timeoutMs: number) {
  const manifestBytes = await fetchBytes(assetUrl(base, tag, MANIFEST_FILE), timeoutMs);
  let signature: Uint8Array;
  try {
    signature = await fetchBytes(assetUrl(base, tag, SIGNATURE_FILE), timeoutMs);
  } catch (error) {
    throw new TrustError(
      `no detached signature is available for ${tag}`,
      "missing_signature",
      "Use an official signed release or explicitly allow an untrusted source.",
    );
  }
  return verifySignedManifest(manifestBytes, signature);
}

async function downloadFile(url: string, target: string, timeoutMs: number): Promise<void> {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), timeoutMs);
  try {
    const response = await fetch(url, { signal: controller.signal });
    if (!response.ok) throw new Error(`HTTP ${response.status}`);
    fs.mkdirSync(path.dirname(target), { recursive: true });
    await Bun.write(target, await response.arrayBuffer());
  } finally {
    clearTimeout(timer);
  }
}

export async function downloadAsset(
  asset: string,
  version: string,
  destDir: string,
  timeoutMs = 60_000,
  options: { allowUntrustedSource?: boolean } = {},
): Promise<DownloadedAsset> {
  const failures: string[] = [];
  const tags = assetTags(version);
  if (tags.length === 0) {
    throw new CliError(ExitCode.Usage, "a release version is required to download an asset");
  }
  for (const source of assetSources()) {
    for (const tag of tags) {
      const target = path.join(destDir, asset);
      try {
        const manifest = await fetchSignedManifest(source.base, tag, timeoutMs);
        await downloadFile(assetUrl(source.base, tag, asset), target, timeoutMs);
        verifyAssetBytes(new Uint8Array(fs.readFileSync(target)), manifest, asset);
        return { path: target, source: source.name };
      } catch (error) {
        fs.rmSync(target, { force: true });
        failures.push(
          `${source.name}@${tag}: ${error instanceof Error ? error.message : String(error)}`,
        );
      }
    }
  }
  throw new CliError(
    ExitCode.Transport,
    `no source could provide ${asset} v${version}: ${failures.join("; ")}`,
    "Pass --archive with a local release asset, or check the network and release tag.",
  );
}
