import type { GlobalOptions } from "../args";
import { CliError, ExitCode } from "../errors";
import { noteToolSideEffect } from "../command-spec";
import { callTool } from "../rpc/client";
import { assertCallFamilyUsage, callTimeoutSec, emit, extractPayload } from "../payload";
import { findById, findLiveByProject } from "../registry";
import { resolveTarget, type TargetContext } from "../target";

const TARGET_CONTEXT: TargetContext = { findById, findLiveByProject };

export async function run(positional: string[], opts: GlobalOptions): Promise<number> {
  assertCallFamilyUsage("describe", opts);
  if (positional.length !== 1) {
    throw new CliError(ExitCode.Usage, "describe requires exactly one <tool> argument.");
  }
  const target = resolveTarget(opts, TARGET_CONTEXT);
  const envelope = await callTool(
    "get_tool_detail",
    { name: positional[0] },
    { port: target.port, ipcEndpoint: target.ipcEndpoint, timeoutSec: callTimeoutSec(opts), direct: true },
  );
  const extracted = extractPayload(envelope, { saveImages: opts.saveImages, raw: opts.raw });
  if (extracted.display !== null && typeof extracted.display === "object") {
    const detail = extracted.display as { side_effect?: unknown; name?: unknown };
    if (typeof detail.side_effect === "string") {
      noteToolSideEffect(String(detail.name ?? positional[0]), detail.side_effect);
    }
  }
  return emit(extracted, opts);
}
