import type { GlobalOptions } from "../args";
import {
  catalogCategories,
  nativeCatalogList,
  nativeInstanceId,
  nativeOutcomeForPayload,
} from "../discovery";
import { assertCallFamilyUsage, callTimeoutSec, emit, extractPayload } from "../payload";
import { findById, findLiveByProject } from "../registry";
import { resolveTarget, type TargetContext } from "../target";

const TARGET_CONTEXT: TargetContext = { findById, findLiveByProject };

export async function run(_positional: string[], opts: GlobalOptions): Promise<number> {
  assertCallFamilyUsage("categories", opts);
  const target = resolveTarget(opts, TARGET_CONTEXT);
  const entries = await nativeCatalogList(
    target.ipcEndpoint ?? { kind: "tcp", host: "127.0.0.1", port: target.port },
    nativeInstanceId(target),
    {},
    callTimeoutSec(opts) * 1000,
  );
  const outcome = nativeOutcomeForPayload({ categories: catalogCategories(entries) });
  return emit(extractPayload(outcome, { saveImages: opts.saveImages, raw: opts.raw }), opts);
}
