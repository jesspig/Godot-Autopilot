import fs from "node:fs";
import { createHash } from "node:crypto";
import path from "node:path";

import type { GlobalOptions } from "./args";
import type { NativeCallOutcome } from "./discovery";
import { CliError, exitCodeForGcpError, ExitCode } from "./errors";
import { activeCommandName, err, writeJson } from "./output";

const DEFAULT_TIMEOUT_SEC = 60;

export interface CliToolResult {
  id: number;
  result?: unknown;
  error?: { code: number; message?: string; data?: unknown };
}

export interface ExtractOptions {
  saveImages?: string;
  raw?: boolean;
  projectResults?: boolean;
}

export interface ImageReport {
  mimeType: string;
  bytes: number;
  saved: boolean;
  path?: string;
}

export interface ExtractedPayload {
  display: unknown;
  toolFailed: boolean;
  failureMessage?: string;
}

interface RpcErrorInfo {
  code: number | null;
  message: string;
  data?: unknown;
}

function utcStamp(): string {
  return new Date().toISOString().replace(/[-:.]/g, "");
}

function readRpcError(envelope: unknown): RpcErrorInfo | null {
  if (envelope === null || typeof envelope !== "object") return null;
  const raw = (envelope as { error?: unknown }).error;
  if (raw === undefined || raw === null) return null;
  if (typeof raw === "string") return { code: null, message: raw };
  if (typeof raw !== "object" || Array.isArray(raw)) return { code: null, message: "" };
  const record = raw as { code?: unknown; message?: unknown; data?: unknown };
  const code = typeof record.code === "number" ? record.code : null;
  const message = typeof record.message === "string" ? record.message : "";
  return record.data !== undefined ? { code, message, data: record.data } : { code, message };
}

function formatRpcError(info: RpcErrorInfo): string {
  const text = info.message.trim();
  const body = text === "" ? "the response carried an error envelope" : text;
  const structured =
    info.data !== null && typeof info.data === "object" && !Array.isArray(info.data)
      ? (info.data as Record<string, unknown>).structured_error
      : undefined;
  const structuredCode =
    structured !== null && typeof structured === "object" && !Array.isArray(structured)
      ? (structured as Record<string, unknown>).code
      : undefined;
  const hasStructuredCode = typeof structuredCode === "string" && structuredCode !== "";
  let detail = "";
  if (info.code !== null) detail += `code ${info.code}`;
  if (hasStructuredCode) {
    if (detail !== "") detail += "; ";
    detail += `structured_error=${structuredCode}`;
  }
  const suffix = detail === "" ? "" : ` (${detail})`;
  return `tool failure: ${body}${suffix}`;
}

function hasFailureFields(record: Record<string, unknown>): boolean {
  if ("error" in record) return true;
  const structured = record.structured_error;
  if (structured !== null && typeof structured === "object" && !Array.isArray(structured)) {
    const code = (structured as Record<string, unknown>).code;
    if (typeof code === "string" && code !== "") return true;
  }
  return record.runtime_error === true;
}

function hasInnerError(payload: unknown): boolean {
  if (!payload || typeof payload !== "object" || Array.isArray(payload)) return false;
  const record = payload as Record<string, unknown>;
  if (hasFailureFields(record)) return true;
  const innerResult = record.result !== undefined ? record.result : record.data;
  if (
    innerResult &&
    typeof innerResult === "object" &&
    !Array.isArray(innerResult) &&
    hasFailureFields(innerResult as Record<string, unknown>)
  ) {
    return true;
  }
  if (Array.isArray(record.results)) {
    return record.results.some(
      (item) =>
        item !== null &&
        typeof item === "object" &&
        (((item as Record<string, unknown>).status === "error") ||
          hasFailureFields(item as Record<string, unknown>)),
    );
  }
  return false;
}

function redactedEnvelope(envelope: unknown): unknown {
  const clone = JSON.parse(JSON.stringify(envelope)) as { result?: { content?: unknown } };
  const content = clone.result?.content;
  if (Array.isArray(content)) {
    for (const item of content) {
      if (
        item !== null &&
        typeof item === "object" &&
        (item as Record<string, unknown>).type === "image" &&
        typeof (item as Record<string, unknown>).data === "string"
      ) {
        const record = item as Record<string, unknown>;
        record.data = `<redacted ${Buffer.from(record.data as string, "base64").length} bytes>`;
      }
    }
  }
  return clone;
}

export function isNativeOutcome(value: unknown): value is NativeCallOutcome {
  if (value === null || typeof value !== "object" || Array.isArray(value)) return false;
  const record = value as Record<string, unknown>;
  return "status" in record && "payload" in record && !("result" in record);
}

export interface ToolOutcomeLike {
  ok: boolean;
  code: number;
  message: string;
  retryable: boolean;
  payload?: unknown;
}

function errorEnvelope(code: number, message: string): CliToolResult {
  return { id: 1, error: { code: code === 0 ? -32000 : code, message } };
}

export function toolOutcomeExitCode(outcome: ToolOutcomeLike): number {
  if (outcome.ok) return ExitCode.Success;
  return outcome.code === 0 ? ExitCode.ToolFailure : exitCodeForGcpError(outcome.code);
}

export function toolOutcomeEnvelope(outcome: ToolOutcomeLike): CliToolResult {
  if (!outcome.ok) {
    return errorEnvelope(outcome.code, outcome.message === "" ? `tool failure (code ${String(outcome.code)})` : outcome.message);
  }
  const native: NativeCallOutcome = {
    ok: true,
    status: "ok",
    payload: outcome.payload ?? null,
    task_id: "",
    request_id: "",
    artifact_id: "",
    digest: "",
    error_code: 0,
    error_message: "",
  };
  return nativeResultEnvelope(native);
}

export function nativeResultEnvelope(outcome: NativeCallOutcome): CliToolResult {
  if (outcome.ok) {
    const payload = outcome.payload;
    if (payload !== null && typeof payload === "object" && !Array.isArray(payload) &&
        Array.isArray((payload as { content?: unknown }).content)) {
      return { id: 1, result: { content: (payload as { content: unknown[] }).content } };
    }
    return {
      id: 1,
      result: {
        content: [{ type: "text", text: JSON.stringify(payload ?? null) }],
      },
    };
  }
  const message = outcome.error_message === ""
    ? `native call failed (code ${String(outcome.error_code)})`
    : outcome.error_message;
  return errorEnvelope(outcome.error_code, message);
}

export function nativeExitCode(outcome: NativeCallOutcome): number {
  return outcome.error_code === 0 ? ExitCode.Success : exitCodeForGcpError(outcome.error_code);
}

export function extractPayload(
  envelope: CliToolResult | NativeCallOutcome,
  opts: ExtractOptions = {},
): ExtractedPayload {
  const rpc: CliToolResult = isNativeOutcome(envelope) ? nativeResultEnvelope(envelope) : envelope;
  const rpcError = readRpcError(rpc);
  if (rpcError !== null) {
    const display = opts.raw === true
      ? redactedEnvelope(rpc)
      : {
          error: {
            code: rpcError.code,
            message: rpcError.message,
            ...(rpcError.data !== undefined ? { data: rpcError.data } : {}),
          },
        };
    return { display, toolFailed: true, failureMessage: formatRpcError(rpcError) };
  }

  const result = (rpc as { result?: { content?: unknown; isError?: unknown } }).result;
  const content = result?.content;
  if (!Array.isArray(content) || content.length === 0) {
    throw new CliError(ExitCode.Transport, "the response has no result.content entries.");
  }

  const textPayloads: unknown[] = [];
  const imageReports: ImageReport[] = [];
  let saveDir: string | null = null;
  if (opts.saveImages !== undefined) {
    saveDir = path.resolve(opts.saveImages);
    try {
      fs.mkdirSync(saveDir, { recursive: true });
    } catch {
      throw new CliError(ExitCode.Transport, `cannot create --save-images directory: ${opts.saveImages}`);
    }
  }
  const stamp = utcStamp();
  let imageIndex = 0;
  for (const item of content) {
    if (item === null || typeof item !== "object") continue;
    const record = item as { type?: unknown; text?: unknown; data?: unknown; mimeType?: unknown };
    if (record.type === "text" && typeof record.text === "string") {
      try {
        textPayloads.push(JSON.parse(record.text));
      } catch {
        throw new CliError(ExitCode.Transport, "the business payload is not valid JSON.");
      }
    } else if (record.type === "image" && typeof record.data === "string") {
      const bytes = Buffer.from(record.data, "base64").length;
      const mimeType = typeof record.mimeType === "string" ? record.mimeType : "image/png";
      if (saveDir !== null) {
        const fileName = `gda_${stamp}_${imageIndex}.png`;
        const full = path.join(saveDir, fileName);
        try {
          fs.writeFileSync(full, Buffer.from(record.data, "base64"));
        } catch {
          throw new CliError(ExitCode.Transport, `cannot write image file: ${full}`);
        }
        imageReports.push({ mimeType, bytes, saved: true, path: full });
      } else {
        imageReports.push({ mimeType, bytes, saved: false });
      }
      imageIndex += 1;
    }
  }

  let display: unknown;
  if (textPayloads.length === 1) {
    display = textPayloads[0];
  } else if (textPayloads.length > 1) {
    display = textPayloads;
  } else if (imageReports.length > 0) {
    display = {};
  } else {
    throw new CliError(ExitCode.Transport, "the response carries neither text nor image content.");
  }

  const toolFailed =
    result?.isError === true || (Array.isArray(display) ? display.some(hasInnerError) : hasInnerError(display));

  if (opts.projectResults === true && display !== null && typeof display === "object" && !Array.isArray(display)) {
    const record = display as { results?: unknown; result?: { results?: unknown }; data?: { results?: unknown } };
    for (const candidate of [record.results, record.result?.results, record.data?.results]) {
      if (Array.isArray(candidate)) {
        display = candidate;
        break;
      }
    }
  }

  if (imageReports.length > 0) {
    if (display !== null && typeof display === "object" && !Array.isArray(display)) {
      display = { ...(display as Record<string, unknown>), images: imageReports };
    } else {
      display = { result: display, images: imageReports };
    }
  }

  if (opts.raw === true) {
    display = redactedEnvelope(envelope);
  }

  return { display, toolFailed };
}

export function attachTerminalState(
  display: unknown,
  outcome: NativeCallOutcome,
): unknown {
  if (outcome.terminal_state === undefined || outcome.terminal_state === "") return display;
  if (display === null || typeof display !== "object" || Array.isArray(display)) return display;
  const record = display as Record<string, unknown>;
  const terminal: Record<string, unknown> = {
    terminal_state: outcome.terminal_state,
  };
  if (outcome.error_symbol !== undefined && outcome.error_symbol !== "") {
    terminal.error_symbol = outcome.error_symbol;
  }
  return { ...record, ...terminal };
}

export function taskResultFailed(result: unknown): boolean {
  if (result === null || typeof result !== "object" || Array.isArray(result)) return false;
  const record = result as { isError?: unknown; content?: unknown };
  if (record.isError === true) return true;
  if (!Array.isArray(record.content)) return false;
  for (const item of record.content) {
    if (item === null || typeof item !== "object") continue;
    const part = item as { type?: unknown; text?: unknown };
    if (part.type !== "text" || typeof part.text !== "string") continue;
    try {
      const parsed = JSON.parse(part.text);
      if (hasInnerError(parsed)) return true;
    } catch {
    }
  }
  return false;
}

export function assertCallFamilyUsage(command: string, opts: GlobalOptions): void {
  if (command !== "search" && command !== "tools" &&
      (opts.category !== undefined || opts.tagsText !== undefined || opts.tag !== undefined)) {
    throw new CliError(ExitCode.Usage, "--category, --tags and --tag apply to the search and tools list commands.");
  }
  if (command !== "call" && command !== "batch" && (opts.argsJson !== undefined || opts.argsFile !== undefined)) {
    throw new CliError(ExitCode.Usage, "--args and --args-file only apply to the call and batch commands.");
  }
}

function payloadDiagnostics(text: string): string {
  const bytes = Buffer.byteLength(text, "utf8");
  const digest = createHash("sha256").update(text, "utf8").digest("hex").slice(0, 8);
  return `received ${bytes} bytes, sha256:${digest}, head:${text.slice(0, 40)}`;
}

const ARGS_FILE_SUGGESTION =
  "pass the payload with --args-file PATH when it is longer than a few hundred bytes or contains dense escapes";

export function loadToolArguments(opts: GlobalOptions): Record<string, unknown> {
  if (opts.argsJson !== undefined && opts.argsFile !== undefined) {
    throw new CliError(ExitCode.Usage, "use only one of --args and --args-file.");
  }
  let args: unknown = {};
  if (opts.argsJson !== undefined) {
    try {
      args = JSON.parse(opts.argsJson);
    } catch {
      throw new CliError(
        ExitCode.Usage,
        `--args is not valid JSON (${payloadDiagnostics(opts.argsJson)}). ${ARGS_FILE_SUGGESTION}`,
      );
    }
  } else if (opts.argsFile !== undefined) {
    let text: string;
    try {
      text = opts.argsFile === "-" ? fs.readFileSync(0, "utf8") : fs.readFileSync(opts.argsFile, "utf8");
    } catch {
      throw new CliError(ExitCode.Usage, `cannot read --args-file: ${opts.argsFile}`);
    }
    try {
      args = JSON.parse(text);
    } catch {
      throw new CliError(
        ExitCode.Usage,
        `--args-file does not contain valid JSON: ${opts.argsFile} (${payloadDiagnostics(text)}). ${ARGS_FILE_SUGGESTION}`,
      );
    }
  }
  if (args === null || typeof args !== "object" || Array.isArray(args)) {
    throw new CliError(ExitCode.Usage, "tool arguments must be a JSON object.");
  }
  return args as Record<string, unknown>;
}

export function authTimeoutMs(opts: GlobalOptions): number | undefined {
  if (opts.authTimeoutText === undefined) return undefined;
  const value = Number(opts.authTimeoutText);
  if (!Number.isFinite(value) || value <= 0) {
    throw new CliError(ExitCode.Usage, `--auth-timeout must be a positive number of milliseconds, got: ${opts.authTimeoutText}`);
  }
  return Math.round(value);
}

export function callTimeoutSec(opts: GlobalOptions): number {
  if (opts.timeoutText === undefined) return DEFAULT_TIMEOUT_SEC;
  const n = Number(opts.timeoutText);
  if (!Number.isFinite(n) || n <= 0) {
    throw new CliError(ExitCode.Usage, `--timeout must be a positive number of seconds, got: ${opts.timeoutText}`);
  }
  return n;
}

export function emit(extracted: ExtractedPayload, opts: GlobalOptions): number {
  writeJson(extracted.display, opts, activeCommandName(), !extracted.toolFailed);
  if (extracted.toolFailed) {
    err(extracted.failureMessage ?? "tool-level failure reported in the business payload.");
    return ExitCode.ToolFailure;
  }
  return ExitCode.Success;
}