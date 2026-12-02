import type { GlobalOptions } from "../args";
import { nativeInvokeForTarget } from "../discovery";
import { assertCallFamilyUsage, callTimeoutSec, emit, extractPayload } from "../payload";
import { findById, findLiveByProject } from "../registry";
import { resolveTarget, type TargetContext } from "../target";

const TARGET_CONTEXT: TargetContext = { findById, findLiveByProject };

export async function run(_positional: string[], opts: GlobalOptions): Promise<number> {
  assertCallFamilyUsage("ping", opts);
  const target = resolveTarget(opts, TARGET_CONTEXT);
  const outcome = await nativeInvokeForTarget(target, "ping", {}, {
    timeoutMs: callTimeoutSec(opts) * 1000,
  });
  return emit(extractPayload(outcome, { saveImages: opts.saveImages, raw: opts.raw }), opts);
}
