import type { GlobalOptions } from "../args";
import {
  filterProtocolToolNames,
  nativeCatalogList,
  nativeInstanceId,
  nativeOutcomeForPayload,
  type IpcEndpoint,
  type NativeCatalogEntry,
} from "../discovery";
import { CliError, ExitCode } from "../errors";
import { assertCallFamilyUsage, callTimeoutSec, emit, extractPayload } from "../payload";
import { findById, findLiveByProject } from "../registry";
import { resolveTarget, type TargetContext } from "../target";
import { writeJson } from "./json-output";

const TARGET_CONTEXT: TargetContext = { findById, findLiveByProject };

function tagsFrom(opts: GlobalOptions): string[] {
  if (opts.tagsText === undefined) return [];
  return opts.tagsText
    .split(",")
    .map((tag) => tag.trim())
    .filter((tag) => tag.length > 0);
}

function entryNames(entries: NativeCatalogEntry[]): string[] {
  return entries.map((entry) => entry.name).filter((name) => name !== "");
}

export async function run(positional: string[], opts: GlobalOptions): Promise<number> {
  assertCallFamilyUsage("tools", opts);
  const sub = positional[0];
  if (sub === undefined) {
    throw new CliError(ExitCode.Usage, "tools requires a subcommand: list");
  }
  if (sub !== "list") {
    throw new CliError(ExitCode.Usage, `unknown tools subcommand: ${sub} (expected list)`);
  }
  if (positional.length > 1) {
    throw new CliError(ExitCode.Usage, "tools list takes no positional arguments.");
  }

  const params: Record<string, string> = { limit: "4096" };
  if (opts.category !== undefined) params.category = opts.category;
  const tags = tagsFrom(opts);
  if (tags.length > 0) params.tags = tags.join(",");

  const target = resolveTarget(opts, TARGET_CONTEXT);
  const endpoint: IpcEndpoint = target.ipcEndpoint ?? { kind: "tcp", host: "127.0.0.1", port: target.port };
  const entries = await nativeCatalogList(endpoint, nativeInstanceId(target), params, callTimeoutSec(opts) * 1000);
  const outcome = nativeOutcomeForPayload({ results: entries });
  const extracted = extractPayload(outcome, { saveImages: opts.saveImages, raw: opts.raw });
  if (extracted.toolFailed) return emit(extracted, opts);

  const tools = filterProtocolToolNames(entryNames(entries));
  writeJson({ tools, total: tools.length }, opts);
  return ExitCode.Success;
}
