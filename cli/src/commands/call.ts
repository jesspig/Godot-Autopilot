import type { GlobalOptions } from "../args";
import { toolRisk } from "../command-spec";
import { CliError, ConfirmationRequiredError, ExitCode } from "../errors";
import { nativeInvokeForTarget, type NativeCallOutcome } from "../discovery";
import { err, requireConfirmation, writeJson, type ConfirmationSummary } from "../output";
import { assertCallFamilyUsage, authTimeoutMs, callTimeoutSec, extractPayload, loadToolArguments, nativeExitCode } from "../payload";
import { findById, findLiveByProject } from "../registry";
import { resolveTarget, type TargetContext, type ResolvedTarget } from "../target";
import { appendCliTrace, makeTraceparent, newSpanId, newTraceId } from "../trace";

const TARGET_CONTEXT: TargetContext = { findById, findLiveByProject };

function confirmationSummary(
  tool: string,
  args: Record<string, unknown>,
  target: ResolvedTarget,
): ConfirmationSummary {
  const instance = target.pluginRecord?.instanceId ?? target.instance?.id ?? "";
  return {
    command: "tool.call",
    tool,
    target: instance !== "" ? `instance:${instance}` : `port:${target.port}`,
    risk: toolRisk(tool),
    args: { ...args },
  };
}

function recordCliCall(
  traceId: string,
  tool: string,
  outcome: NativeCallOutcome,
  startedAt: number,
  transport: string,
): void {
  const errorCode = outcome.ok
    ? ""
    : String(outcome.error_code === 0 ? "tool_error" : outcome.error_code);
  const finishedAt = Date.now();
  appendCliTrace({
    trace_id: traceId,
    span_id: newSpanId(),
    event_id: newSpanId(),
    kind: "tool_call",
    tool,
    ok: errorCode === "",
    error_code: errorCode,
    duration_ms: finishedAt - startedAt,
    wall_start_ms: startedAt,
    wall_end_ms: finishedAt,
    transport,
    attempt: 1,
  });
}

function needsConfirmation(outcome: NativeCallOutcome): boolean {
  return outcome.status === "needs_confirmation";
}

export async function run(positional: string[], opts: GlobalOptions): Promise<number> {
  assertCallFamilyUsage("call", opts);
  if (positional.length !== 1) {
    throw new CliError(ExitCode.Usage, "call requires exactly one <tool> argument.");
  }
  const tool = positional[0];
  const args = loadToolArguments(opts);
  if (opts.confirm === true) args.confirm = true;

  const target = opts.socketText !== undefined
    ? resolveTarget({ portText: undefined, id: undefined, project: opts.project, socketText: opts.socketText }, TARGET_CONTEXT)
    : resolveTarget(opts, TARGET_CONTEXT);
  const ipcEndpoint = target.ipcEndpoint ?? (opts.socketText !== undefined
    ? { path: opts.socketText, token: process.env.GODOT_AUTOPILOT_IPC_TOKEN ?? "" }
    : undefined);
  const summary = confirmationSummary(tool, args, target);
  if (toolRisk(tool) === "high" || opts.confirm === true) {
    requireConfirmation(summary, opts);
  }

  const timeoutSec = callTimeoutSec(opts);
  if (opts.progress === true) {
    err("progress is not available on the native call path");
  }
  const traceId = newTraceId();
  makeTraceparent(traceId);
  const startedAt = Date.now();

  const outcome = await nativeInvokeForTarget(
    { ...target, ipcEndpoint },
    tool,
    args,
    { confirm: opts.confirm === true, timeoutMs: timeoutSec * 1000, authTimeoutMs: authTimeoutMs(opts) },
  );
  recordCliCall(traceId, tool, outcome, startedAt, "ipc");

  if (needsConfirmation(outcome)) {
    throw new ConfirmationRequiredError(
      `gda tool.call ${tool} needs confirmation; no result was applied and nothing was re-sent.`,
      { ...summary, args: { ...args } },
      "re-run with --confirm after reviewing the tool, target, risk and arguments.",
    );
  }

  const extracted = extractPayload(outcome, { saveImages: opts.saveImages, raw: opts.raw });
  writeJson(extracted.display, opts, "tool.call", !extracted.toolFailed);
  if (extracted.toolFailed || !outcome.ok) {
    err(extracted.failureMessage ?? outcome.error_message ?? "tool-level failure reported in the business payload.");
    return extracted.toolFailed ? ExitCode.ToolFailure : nativeExitCode(outcome);
  }
  return ExitCode.Success;
}