import { describe, expect, test } from "bun:test";
import path from "node:path";

const project = process.env.GDA_LIVE_PROJECT ?? "";
const enabled = project !== "";
const root = path.resolve(import.meta.dir, "..", "..");
const cli = path.join(root, "cli", "bin", "gda.ts");

interface CliResult {
  exit: number;
  output: string;
}

function runCli(args: string[]): Promise<CliResult> {
  return new Promise((resolve, reject) => {
    let output = "";
    const child = Bun.spawn([process.execPath, cli, ...args, "--project", project], {
      cwd: root,
      stdout: "pipe",
      stderr: "pipe",
    });
    const stream = (chunk: Uint8Array | string) => { output += String(chunk); };
    void new Response(child.stdout).text().then(stream).catch(() => undefined);
    void new Response(child.stderr).text().then(stream).catch(() => undefined);
    child.exited.then((exit) => resolve({ exit, output }), reject);
  });
}

describe.skipIf(!enabled)("live CLI GCP confirmation over real editor", () => {
  test("missing --confirm exits 4 without sending a tool call", async () => {
    const result = await runCli(["call", "delete_scene_node", "--args", JSON.stringify({ path: "./TtySmoke" })]);
    expect(result.exit).toBe(4);
    expect(result.output).toContain("confirm ");
    expect(result.output).not.toContain("Accept?");
  });

  test("with --confirm the call executes non-interactively", async () => {
    const created = await runCli(["call", "create_scene_node", "--args", JSON.stringify({ parent_path: ".", name: "TtySmoke", type: "Node2D" }), "--confirm"]);
    expect(created.exit).toBe(0);
    const removed = await runCli(["call", "delete_scene_node", "--args", JSON.stringify({ path: "./TtySmoke" }), "--confirm"]);
    expect(removed.exit).toBe(0);
    expect(removed.output).not.toContain("Accept?");
  });
});
