import type { GlobalOptions } from "../args";
import { fnv1a32 } from "../hash";
import { ENVELOPE_SCHEMA_VERSION, PROTOCOL_VERSION } from "../protocol-version";
import { CLI_VERSION } from "../version";
import { CliError, ExitCode } from "../errors";
import { nativeInvokeForTarget } from "../discovery";
import { assertCallFamilyUsage, callTimeoutSec, extractPayload } from "../payload";
import { findById, findLiveByProject } from "../registry";
import { resolveTarget, type ResolvedTarget, type TargetContext } from "../target";
import { writeJson } from "./json-output";

const TARGET_CONTEXT: TargetContext = { findById, findLiveByProject };

function asRecord(value: unknown): Record<string, unknown> {
  if (value !== null && typeof value === "object" && !Array.isArray(value)) {
    return value as Record<string, unknown>;
  }
  return {};
}

export function buildStatus(target: ResolvedTarget, payload: Record<string, unknown>): Record<string, unknown> {
  const pluginVersion =
    typeof payload.version === "string" ? payload.version : target.pluginVersion;
  const toolCount =
    typeof payload.tool_count === "number" ? payload.tool_count : 0;
  return {
    schema_version: ENVELOPE_SCHEMA_VERSION,
    ok: true,
    command: "editor.status",
    project:
      target.pluginRecord?.projectPath ??
      target.instance?.project ??
      (payload.project as string | undefined) ??
      "",
    pid: target.pluginRecord?.pid ?? target.instance?.pid ?? null,
    instance_id: target.pluginRecord?.instanceId ?? target.instance?.id ?? "",
    plugin_version: pluginVersion,
    cli_version: CLI_VERSION,
    protocol_version: String(PROTOCOL_VERSION),
    port: target.port,
    ipc_kind: target.ipcEndpoint?.kind ?? "",
    toolset_hash: fnv1a32(`${pluginVersion}:${toolCount}`),
    server: payload,
  };
}

export async function run(_positional: string[], opts: GlobalOptions): Promise<number> {
  assertCallFamilyUsage("status", opts);
  try {
    const target = resolveTarget(opts, TARGET_CONTEXT);
    const outcome = await nativeInvokeForTarget(target, "system_status", {}, {
      timeoutMs: callTimeoutSec(opts) * 1000,
    });
    const extracted = extractPayload(outcome, { saveImages: opts.saveImages, raw: opts.raw });
    const payload = asRecord(extracted.display);
    const status = buildStatus(target, payload);
    writeJson(status, opts, "editor.status", !extracted.toolFailed);
    return extracted.toolFailed ? ExitCode.ToolFailure : ExitCode.Success;
  } catch (error) {
    if (error instanceof CliError) {
      writeJson(
        {
          schema_version: 1,
          ok: false,
          command: "editor.status",
          cli_version: CLI_VERSION,
          error: error.message,
          port: null,
          ipc_kind: "",
          toolset_hash: "",
        },
        opts,
        "editor.status",
        false,
      );
      return error.code;
    }
    throw error;
  }
}
