import fs from "node:fs";

import type { GlobalOptions } from "../args";
import { toolRisk } from "../command-spec";
import { CliError, ExitCode, isIpcRequestSent } from "../errors";
import type { IpcEndpoint } from "../ipc/client";
import { nativeToolInvoke, type NativeCallOutcome } from "../discovery";
import { normalizeEnvelope, recordConfirmation, writeEnvelope, batchStatus } from "../output";
import type { ConfirmationSummary } from "../output";
import { assertCallFamilyUsage, callTimeoutSec, extractPayload, nativeExitCode } from "../payload";
import { findById, findLiveByProject } from "../registry";
import { resolveTarget, type TargetContext } from "../target";

const TARGET_CONTEXT: TargetContext = { findById, findLiveByProject };

export function batchFailureEntry(index: number, tool: string, error: string): {
  index: number;
  tool: string;
  ok: boolean;
  display: unknown;
  error?: string;
} {
  return {
    index,
    tool,
    ok: false,
    display: { error },
    error,
  };
}

export function batchExitCode(
  results: readonly { ok: boolean }[],
  errorCodes: readonly number[] = [],
): number {
  const priority = [
    ExitCode.Usage,
    ExitCode.Transport,
    ExitCode.Interrupted,
    ExitCode.ConfirmationRequired,
  ];
  for (const code of priority) {
    if (errorCodes.includes(code)) return code;
  }
  return results.every((result) => result.ok) && !errorCodes.includes(ExitCode.ToolFailure)
    ? ExitCode.Success
    : ExitCode.ToolFailure;
}

interface BatchOperation {
  tool: string;
  args: Record<string, unknown>;
  confirm?: boolean;
}

export interface BatchControl {
  stop_on_error: boolean;
  continue_on_error: boolean;
}

export function readBatchControl(parsed: unknown): BatchControl {
  if (Array.isArray(parsed)) {
    return { stop_on_error: false, continue_on_error: true };
  }
  if (parsed === null || typeof parsed !== "object" || Array.isArray(parsed)) {
    throw new CliError(ExitCode.Usage, "batch --args-file must be a JSON array of operations or an object with an operations array.");
  }
  const record = parsed as Record<string, unknown>;
  const control: BatchControl = { stop_on_error: false, continue_on_error: true };
  if (record.stop_on_error !== undefined) {
    if (typeof record.stop_on_error !== "boolean") {
      throw new CliError(ExitCode.Usage, "batch stop_on_error must be a boolean.");
    }
    control.stop_on_error = record.stop_on_error;
  }
  if (record.continue_on_error !== undefined) {
    if (typeof record.continue_on_error !== "boolean") {
      throw new CliError(ExitCode.Usage, "batch continue_on_error must be a boolean.");
    }
    control.continue_on_error = record.continue_on_error;
  }
  for (const key of Object.keys(record)) {
    if (key === "operations" || key === "stop_on_error" || key === "continue_on_error") continue;
    if (key === "rollback_on_error") continue;
    throw new CliError(ExitCode.Usage, `batch unknown control key: ${key}.`);
  }
  if (control.stop_on_error && control.continue_on_error) {
    throw new CliError(ExitCode.Usage, "batch stop_on_error and continue_on_error cannot both be true.");
  }
  return control;
}

function readBatchFile(filePath: string): { operations: BatchOperation[]; control: BatchControl } {
  let text: string;
  try {
    text = filePath === "-" ? fs.readFileSync(0, "utf8") : fs.readFileSync(filePath, "utf8");
  } catch {
    throw new CliError(ExitCode.Usage, `cannot read --args-file: ${filePath}`);
  }
  let parsed: unknown;
  try {
    parsed = JSON.parse(text);
  } catch {
    throw new CliError(ExitCode.Usage, `--args-file does not contain valid JSON: ${filePath}`);
  }
  const operations =
    Array.isArray(parsed)
      ? parsed
      : parsed !== null && typeof parsed === "object" && !Array.isArray(parsed)
        ? (parsed as { operations?: unknown }).operations
        : undefined;
  if (!Array.isArray(operations)) {
    throw new CliError(
      ExitCode.Usage,
      "batch --args-file must be a JSON array of operations or an object with an operations array.",
    );
  }
  const control = readBatchControl(parsed);
  const mapped = operations.map((item, index) => {
    if (item === null || typeof item !== "object" || Array.isArray(item)) {
      throw new CliError(ExitCode.Usage, `batch operation ${index} must be an object.`);
    }
    const record = item as { tool?: unknown; args?: unknown; confirm?: unknown };
    if (typeof record.tool !== "string" || record.tool === "") {
      throw new CliError(ExitCode.Usage, `batch operation ${index} is missing a tool name.`);
    }
    if (
      record.args !== undefined &&
      (record.args === null || typeof record.args !== "object" || Array.isArray(record.args))
    ) {
      throw new CliError(ExitCode.Usage, `batch operation ${index} args must be an object.`);
    }
    const operation: BatchOperation = {
      tool: record.tool,
      args: (record.args ?? {}) as Record<string, unknown>,
    };
    if (record.confirm !== undefined) {
      if (typeof record.confirm !== "boolean") {
        throw new CliError(ExitCode.Usage, `batch operation ${index} confirm must be a boolean.`);
      }
      operation.confirm = record.confirm;
    }
    return operation;
  });
  return { operations: mapped, control };
}

const LOOPBACK_HOSTS = new Set(["127.0.0.1", "::1", "[::1]"]);

export function parseLoopbackTcpEndpoint(socketText: string, token: string): IpcEndpoint {
  const address = socketText.slice(4);
  const separator = address.lastIndexOf(":");
  const host = separator > 0 ? address.slice(0, separator) : "";
  const port = separator > 0 ? Number(address.slice(separator + 1)) : Number.NaN;
  if (LOOPBACK_HOSTS.has(host) && Number.isInteger(port) && port > 0 && port <= 65535) {
    return {
      kind: "tcp",
      host: host === "[::1]" ? "::1" : host,
      port,
      token,
    };
  }
  throw new CliError(
    ExitCode.Usage,
    `invalid tcp IPC endpoint: ${socketText}.`,
    "Use a socket path or a loopback-only endpoint such as tcp:127.0.0.1:<port>.",
  );
}

interface BatchTarget {
  endpoint: IpcEndpoint;
  instanceId: string;
}

function resolveBatchTarget(opts: GlobalOptions): BatchTarget {
  if (opts.socketText !== undefined) {
    const token = process.env.GODOT_AUTOPILOT_IPC_TOKEN ?? "";
    const endpoint = opts.socketText.startsWith("tcp:")
      ? parseLoopbackTcpEndpoint(opts.socketText, token)
      : { path: opts.socketText, token };
    return { endpoint, instanceId: "" };
  }
  const target = resolveTarget(opts, TARGET_CONTEXT);
  if (target.ipcEndpoint === undefined) {
    throw new CliError(
      ExitCode.Transport,
      "batch requires a reachable IPC endpoint; pass --socket or ensure the target instance exposes one.",
      "Run 'gda editor status' to inspect the instance endpoint.",
    );
  }
  return {
    endpoint: target.ipcEndpoint,
    instanceId: target.pluginRecord?.instanceId ?? target.instance?.id ?? "",
  };
}

function outcomeExitCode(outcome: NativeCallOutcome): number {
  if (outcome.status === "needs_confirmation") return ExitCode.ConfirmationRequired;
  if (outcome.ok) return ExitCode.Success;
  if (outcome.error_code === 0) return ExitCode.Transport;
  return nativeExitCode(outcome);
}

function confirmationSummary(operation: BatchOperation, endpoint: IpcEndpoint, index: number): ConfirmationSummary {
  return {
    command: `tool.batch[${index}]`,
    tool: operation.tool,
    target: endpoint.path !== undefined && endpoint.path !== "" ? `socket:${endpoint.path}` : `port:${endpoint.port}`,
    risk: toolRisk(operation.tool),
    args: { ...operation.args },
    items: index + 1,
  };
}

export async function run(positional: string[], opts: GlobalOptions): Promise<number> {
  assertCallFamilyUsage("batch", opts);
  if (positional.length !== 0) {
    throw new CliError(ExitCode.Usage, "batch takes a single --args-file and no positional arguments.");
  }
  if (opts.argsFile === undefined) {
    throw new CliError(ExitCode.Usage, "batch requires --args-file <path> (use - for stdin).");
  }
  if (opts.argsJson !== undefined) {
    throw new CliError(ExitCode.Usage, "batch uses --args-file only; --args is not supported.");
  }
  const { operations, control } = readBatchFile(opts.argsFile);
  const { endpoint, instanceId } = resolveBatchTarget(opts);
  const timeoutSec = callTimeoutSec(opts);
  {
    const results: { index: number; tool: string; ok: boolean; display: unknown; error?: string }[] = [];
    const errorCodes: number[] = [];
    let stoppedByControl = false;
    for (let index = 0; index < operations.length; index += 1) {
      const operation = operations[index];
      const args: Record<string, unknown> = { ...operation.args };
      const risk = toolRisk(operation.tool);
      const summary = confirmationSummary(operation, endpoint, index);
      if (risk === "high") {
        if (operation.confirm !== true) {
          results.push(batchFailureEntry(
            index,
            operation.tool,
            `CONFIRMATION_REQUIRED: each high-risk batch item needs confirm=true (${summary.command}).`,
          ));
          errorCodes.push(ExitCode.ConfirmationRequired);
          if (control.stop_on_error) {
            stoppedByControl = true;
            break;
          }
          continue;
        }
        recordConfirmation(summary);
      }
      if (operation.confirm === true) {
        args.confirm = true;
      }
      try {
        const outcome = await nativeToolInvoke(endpoint, instanceId, operation.tool, args, {
          confirm: operation.confirm === true,
          timeoutMs: timeoutSec * 1000,
        });
        const extracted = extractPayload(outcome, { raw: opts.raw });
        const businessFailure = outcome.ok && extracted.toolFailed;
        const failureCode = businessFailure ? ExitCode.Success : outcomeExitCode(outcome);
        if (failureCode !== ExitCode.Success) errorCodes.push(failureCode);
        results.push({
          index,
          tool: operation.tool,
          ok: !extracted.toolFailed && failureCode === ExitCode.Success,
          display: extracted.display,
        });
        if (!businessFailure && failureCode === ExitCode.Transport) {
          break;
        }
        if (!results[results.length - 1].ok && control.stop_on_error) {
          stoppedByControl = true;
          break;
        }
      } catch (error) {
        const message = error instanceof Error ? error.message : String(error);
        const code = error instanceof CliError ? error.code : ExitCode.ToolFailure;
        errorCodes.push(code);
        results.push(batchFailureEntry(index, operation.tool, message));
        if (isIpcRequestSent(error) || code === ExitCode.Transport) {
          break;
        }
        if (control.stop_on_error) {
          stoppedByControl = true;
          break;
        }
      }
    }
    const status = batchStatus(results);
    const envelope = normalizeEnvelope(
      {
        schema_version: 1,
        ok: status.failed === 0,
        data: {
          results,
          status: status.partial ? "partial" : "complete",
          partial: status.partial,
          stop_on_error: control.stop_on_error,
          continue_on_error: control.continue_on_error,
          stopped_by_control: stoppedByControl,
        },
      },
      "tool.batch",
      opts,
      status.failed === 0,
    );
    envelope.meta = { ...envelope.meta, ...status };
    writeEnvelope(envelope, opts);
    return batchExitCode(results, errorCodes);
  }
}
