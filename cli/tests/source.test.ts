import { afterEach, beforeEach, describe, expect, test } from "bun:test";
import { createHash, generateKeyPairSync, sign } from "node:crypto";
import fs from "node:fs";
import path from "node:path";

import { downloadAsset } from "../src/source";
import { MANIFEST_HEADER } from "../src/trust";

let tmp: string;
let previousGithub: string | undefined;

beforeEach(() => {
  const base = process.env.GDA_TEST_TMPDIR ?? path.join(process.cwd(), "build", "cli-test-tmp");
  fs.mkdirSync(base, { recursive: true });
  tmp = fs.mkdtempSync(path.join(base, "gda-source-"));
  previousGithub = process.env.GDA_GITHUB_BASE;
  previousKey = fs.existsSync(trustFile) ? fs.readFileSync(trustFile, "utf8") : undefined;
  const doc = JSON.parse(previousKey ?? "{}");
  const encoded = generated.publicKey.export({ type: "spki", format: "der" }).toString("base64");
  doc.keys = [{ key_id: publicKeyId, status: "active", public_key_base64: encoded }];
  doc.active_key_id = publicKeyId;
  fs.writeFileSync(trustFile, JSON.stringify(doc, null, 2), "utf8");
});

afterEach(() => {
  if (previousGithub === undefined) delete process.env.GDA_GITHUB_BASE;
  else process.env.GDA_GITHUB_BASE = previousGithub;
  if (previousKey === undefined) fs.rmSync(trustFile, { force: true });
  else fs.writeFileSync(trustFile, previousKey, "utf8");
  fs.rmSync(tmp, { recursive: true, force: true });
});

let previousKey: string | undefined;
let previousKeyId: string | undefined;
const generated = generateKeyPairSync("ed25519");
const privateKey = generated.privateKey;
const otherKey = generateKeyPairSync("ed25519").privateKey;

const publicKeyId = "gda-test-key";
const trustFile = path.join(process.cwd(), "cli", "assets", "trust", "keys.json");

function signedSum(asset: string, digest: string, key = privateKey, keyId = publicKeyId): { manifest: string; signature: Buffer } {
  const manifest = `# ${MANIFEST_HEADER} ${keyId}
${digest}  ${asset}
`;
  return { manifest, signature: sign(null, Buffer.from(manifest, "utf8"), key) };
}

function startServer(
  body: Buffer,
  digest: string,
  acceptedTag: string,
  options: { signature?: Buffer; manifest?: string; withSignature?: boolean; withManifest?: boolean } = {},
): { server: ReturnType<typeof Bun.serve>; base: string } {
  const server = Bun.serve({
    port: 0,
    hostname: "127.0.0.1",
    fetch: (request) => {
      const url = new URL(request.url);
      if (!url.pathname.startsWith(`/download/${acceptedTag}/`)) {
        return new Response("not found", { status: 404 });
      }
      if (url.pathname.endsWith("sha256sums.txt.sig")) {
        if (options.withSignature === false || options.signature === undefined) {
          return new Response("not found", { status: 404 });
        }
        return new Response(new Uint8Array(options.signature));
      }
      if (url.pathname.endsWith("sha256sums.txt")) {
        if (options.withManifest === false) return new Response("not found", { status: 404 });
        if (options.manifest !== undefined) {
          return new Response(options.manifest, { headers: { "content-type": "text/plain" } });
        }
        return new Response(`gda-0.3.2-windows-x64.zip  ${digest}\n`, {
          headers: { "content-type": "text/plain" },
        });
      }
      if (url.pathname.endsWith("gda-0.3.2-windows-x64.zip")) {
        return new Response(new Uint8Array(body), {
          headers: { "content-type": "application/octet-stream" },
        });
      }
      return new Response("not found", { status: 404 });
    },
  });
  return { server, base: `http://127.0.0.1:${server.port}` };
}

describe("asset source", () => {
  test("Release tag 无 v 前缀时回退并校验", async () => {
    const body = Buffer.from("asset-bytes");
    const digest = createHash("sha256").update(body).digest("hex");
    const sum = signedSum("gda-0.3.2-windows-x64.zip", digest);
    const good = startServer(body, digest, "0.3.2", { manifest: sum.manifest, signature: sum.signature });
    process.env.GDA_GITHUB_BASE = good.base;
    try {
      const downloaded = await downloadAsset("gda-0.3.2-windows-x64.zip", "0.3.2", tmp);
      expect(downloaded.source).toBe("github");
      expect(fs.readFileSync(downloaded.path, "utf8")).toBe("asset-bytes");
    } finally {
      good.server.stop(true);
    }
  });

  test("Release tag 带 v 前缀时直接命中", async () => {
    const body = Buffer.from("asset-bytes");
    const digest = createHash("sha256").update(body).digest("hex");
    const sum = signedSum("gda-0.3.2-windows-x64.zip", digest);
    const good = startServer(body, digest, "v0.3.2", { manifest: sum.manifest, signature: sum.signature });
    process.env.GDA_GITHUB_BASE = good.base;
    try {
      const downloaded = await downloadAsset("gda-0.3.2-windows-x64.zip", "0.3.2", tmp);
      expect(downloaded.source).toBe("github");
    } finally {
      good.server.stop(true);
    }
  });

  test("校验和不一致时拒绝", async () => {
    const body = Buffer.from("asset-bytes");
    const sum = signedSum("gda-0.3.2-windows-x64.zip", "0".repeat(64));
    const good = startServer(body, "0".repeat(64), "0.3.2", { manifest: sum.manifest, signature: sum.signature });
    process.env.GDA_GITHUB_BASE = good.base;
    try {
      await expect(downloadAsset("gda-0.3.2-windows-x64.zip", "0.3.2", tmp)).rejects.toThrow(
        /checksum mismatch/,
      );
    } finally {
      good.server.stop(true);
    }
  });

  test("未签名清单时拒绝", async () => {
    const body = Buffer.from("asset-bytes");
    const digest = createHash("sha256").update(body).digest("hex");
    const sum = signedSum("gda-0.3.2-windows-x64.zip", digest);
    const good = startServer(body, digest, "0.3.2", { manifest: sum.manifest, withSignature: false });
    process.env.GDA_GITHUB_BASE = good.base;
    try {
      await expect(downloadAsset("gda-0.3.2-windows-x64.zip", "0.3.2", tmp)).rejects.toThrow(/no detached signature/);
    } finally {
      good.server.stop(true);
    }
  });

  test("清单被篡改时拒绝", async () => {
    const body = Buffer.from("asset-bytes");
    const digest = createHash("sha256").update(body).digest("hex");
    const sum = signedSum("gda-0.3.2-windows-x64.zip", digest);
    const tampered = sum.manifest.replace(digest, "f".repeat(64));
    const good = startServer(body, digest, "0.3.2", { manifest: tampered, signature: sum.signature });
    process.env.GDA_GITHUB_BASE = good.base;
    try {
      await expect(downloadAsset("gda-0.3.2-windows-x64.zip", "0.3.2", tmp)).rejects.toThrow(/invalid sha256 digest|signature verification failed/);
    } finally {
      good.server.stop(true);
    }
  });

  test("错误签名 key 时拒绝", async () => {
    const body = Buffer.from("asset-bytes");
    const digest = createHash("sha256").update(body).digest("hex");
    const sum = signedSum("gda-0.3.2-windows-x64.zip", digest, otherKey);
    const good = startServer(body, digest, "0.3.2", { manifest: sum.manifest, signature: sum.signature });
    process.env.GDA_GITHUB_BASE = good.base;
    try {
      await expect(downloadAsset("gda-0.3.2-windows-x64.zip", "0.3.2", tmp)).rejects.toThrow(/invalid sha256 digest|signature verification failed/);
    } finally {
      good.server.stop(true);
    }
  });

  test("未知版本无清单时拒绝", async () => {
    const body = Buffer.from("asset-bytes");
    const digest = createHash("sha256").update(body).digest("hex");
    const good = startServer(body, digest, "0.3.2", { withManifest: false });
    process.env.GDA_GITHUB_BASE = good.base;
    try {
      await expect(downloadAsset("gda-0.3.2-windows-x64.zip", "0.9.9", tmp)).rejects.toThrow(/no source could provide/);
    } finally {
      good.server.stop(true);
    }
  });
});
