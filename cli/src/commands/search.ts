import type { GlobalOptions } from "../args";
import {
  catalogCategories,
  filterProtocolTools,
  nativeCatalogList,
  nativeCatalogSearch,
  nativeInstanceId,
  nativeOutcomeForPayload,
  type IpcEndpoint,
} from "../discovery";
import { CliError, ExitCode } from "../errors";
import { assertCallFamilyUsage, callTimeoutSec, emit, extractPayload } from "../payload";
import { findById, findLiveByProject } from "../registry";
import { resolveTarget, type TargetContext } from "../target";
import { writeJson } from "./json-output";

const TARGET_CONTEXT: TargetContext = { findById, findLiveByProject };

function searchResults(payload: unknown): Array<{ name: string; score: number }> {
  if (payload === null || typeof payload !== "object" || Array.isArray(payload)) return [];
  const results = (payload as { results?: unknown }).results;
  if (!Array.isArray(results)) return [];
  const entries: Array<{ name: string; score: number }> = [];
  for (const item of results) {
    if (item === null || typeof item !== "object" || Array.isArray(item)) continue;
    const record = item as { name?: unknown; score?: unknown };
    if (typeof record.name !== "string" || record.name === "") continue;
    entries.push({ name: record.name, score: typeof record.score === "number" ? record.score : 0 });
  }
  return filterProtocolTools(entries);
}

export async function run(positional: string[], opts: GlobalOptions): Promise<number> {
  assertCallFamilyUsage("search", opts);
  if (positional.length > 1) {
    throw new CliError(ExitCode.Usage, "search takes at most one [query] argument.");
  }
  const target = resolveTarget(opts, TARGET_CONTEXT);
  const endpoint: IpcEndpoint = target.ipcEndpoint ?? { kind: "tcp", host: "127.0.0.1", port: target.port };
  const instanceId = nativeInstanceId(target);
  const timeoutMs = callTimeoutSec(opts) * 1000;
  if (positional.length === 0) {
    const entries = await nativeCatalogList(endpoint, instanceId, {}, timeoutMs);
    const outcome = nativeOutcomeForPayload({ categories: catalogCategories(entries) });
    const extracted = extractPayload(outcome, { saveImages: opts.saveImages, raw: opts.raw });
    if (extracted.toolFailed) return emit(extracted, opts);
    writeJson(extracted.display, opts);
    return ExitCode.Success;
  }

  const params: Record<string, string> = { query: positional[0] };
  if (opts.category !== undefined) params.category = opts.category;
  if (opts.tagsText !== undefined) {
    const tags = opts.tagsText
      .split(",")
      .map((tag) => tag.trim())
      .filter((tag) => tag.length > 0);
    if (tags.length > 0) params.tags = tags.join(",");
  }
  const found = await nativeCatalogSearch(endpoint, instanceId, params, timeoutMs);
  const outcome = nativeOutcomeForPayload({ results: found });
  const extracted = extractPayload(outcome, { saveImages: opts.saveImages, raw: opts.raw });
  if (extracted.toolFailed) return emit(extracted, opts);
  writeJson({ results: searchResults(extracted.display) }, opts);
  return ExitCode.Success;
}
