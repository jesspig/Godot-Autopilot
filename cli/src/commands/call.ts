import type { GlobalOptions } from "../args";
import { toolRisk } from "../command-spec";
import { CliError, ConfirmationRequiredError, ExitCode } from "../errors";
import { nativeInvokeForTarget, type NativeCallOutcome } from "../discovery";
import { err, requireConfirmation, writeJson, type ConfirmationSummary } from "../output";
import { assertCallFamilyUsage, attachTerminalState, authTimeoutMs, callTimeoutSec, extractPayload, loadToolArguments, nativeExitCode } from "../payload";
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

function nativeTaskFailureMessage(raw: string): string {
  if (raw === "") return "native tool task failed.";
  try {
    const parsed = JSON.parse(raw) as Record<string, unknown>;
    if (parsed !== null && typeof parsed === "object" && !Array.isArray(parsed)) {
      const detail = typeof parsed.error === "string" ? parsed.error : typeof parsed.message === "string" ? parsed.message : "";
      if (detail !== "") return detail;
    }
  } catch {
  }
  return raw;
}

function nativeTaskFailureEnvelope(
  outcome: NativeCallOutcome,
  opts: GlobalOptions,
): { display: unknown; message: string } | undefined {
  if (outcome.ok || outcome.error_symbol === undefined || outcome.error_symbol === "") return undefined;
  const code = outcome.error_symbol;
  const message = nativeTaskFailureMessage(outcome.error_message);
  return {
    display: {
      schema_version: 1,
      ok: false,
      command: "tool.call",
      data: null,
      error: { code, message, retryable: false },
      meta: {
        instance_id: "",
        project: opts.project ?? "",
        duration_ms: 0,
        task_id: outcome.task_id,
      },
      warnings: [],
    },
    message,
  };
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
    { confirm: opts.confirm === true, timeoutMs: timeoutSec * 1000, authTimeoutMs: authTimeoutMs(opts), waitForTerminal: opts.callWait === true },
  );
  recordCliCall(traceId, tool, outcome, startedAt, "ipc");

  if (needsConfirmation(outcome)) {
    throw new ConfirmationRequiredError(
      `gda tool.call ${tool} needs confirmation; no result was applied and nothing was re-sent.`,
      { ...summary, args: { ...args } },
      "re-run with --confirm after reviewing the tool, target, risk and arguments.",
    );
  }

  const nativeFailure = nativeTaskFailureEnvelope(outcome, opts);
  if (nativeFailure !== undefined) {
    writeJson(nativeFailure.display, opts, "tool.call", false);
    err(nativeFailure.message);
    return ExitCode.ToolFailure;
  }

  const extracted = extractPayload(outcome, { saveImages: opts.saveImages, raw: opts.raw });
  const display = opts.raw === true
    ? extracted.display
    : attachTerminalState(extracted.display, outcome);
  writeJson(display, opts, "tool.call", !extracted.toolFailed && outcome.ok);
  if (extracted.toolFailed || !outcome.ok) {
    const failure = outcome.error_message !== "" && outcome.terminal_state !== undefined
      ? outcome.error_message
      : extracted.failureMessage ?? outcome.error_message ?? "tool-level failure reported in the business payload.";
    err(failure);
    return extracted.toolFailed ? ExitCode.ToolFailure : nativeExitCode(outcome);
  }
  return ExitCode.Success;
}