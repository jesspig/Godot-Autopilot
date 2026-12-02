import type { GlobalOptions } from "../args";
import { noteToolSideEffect } from "../command-spec";
import {
  nativeCatalogDescribe,
  nativeInstanceId,
  nativeOutcomeForPayload,
} from "../discovery";
import { CliError, ExitCode } from "../errors";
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
  const detail = await nativeCatalogDescribe(
    target.ipcEndpoint ?? { kind: "tcp", host: "127.0.0.1", port: target.port },
    nativeInstanceId(target),
    positional[0],
    callTimeoutSec(opts) * 1000,
  );
  const outcome = nativeOutcomeForPayload(detail);
  const extracted = extractPayload(outcome, { saveImages: opts.saveImages, raw: opts.raw });
  if (extracted.display !== null && typeof extracted.display === "object") {
    const record = extracted.display as { side_effect?: unknown; name?: unknown };
    if (typeof record.side_effect === "string") {
      noteToolSideEffect(String(record.name ?? positional[0]), record.side_effect);
    }
  }
  return emit(extracted, opts);
}
