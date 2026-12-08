import { CAPTURE_ROOT_PLACEHOLDER } from "./golden_env";

const ISO_TIMESTAMP = /\b\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.\d+)?Z?\b/g;
const EPOCH_MILLIS = /\b1\d{12}\b/g;
const WINDOWS_ABSOLUTE = /(?:^|[^A-Za-z0-9])(?:[A-Za-z]:)(?:\\\\|\\|\/)(?:[^\s"|<>]*)/g;
const POSIX_ABSOLUTE = /(?:^|[\s"'(=:[,])(\/(?:[^\s"|<>/]+\/)+[^\s"|<>/]*)/g;

export const NORMALIZATION_RULES: readonly string[] = [
  "采集根目录绝对路径（原样与 JSON 转义两种形态）替换为 <ROOT>",
  "其余 Windows 绝对路径替换为 <ABS_PATH>，避免 host 专属路径进入夹具",
  "其余 POSIX 绝对路径（两层及以上）替换为 <ABS_PATH>",
  "ISO-8601 时间戳替换为 <TIMESTAMP>",
  "13 位毫秒时间戳替换为 <EPOCH_MS>",
];

function escapedRoot(root: string): string {
  return root.replace(/\\/g, "\\\\");
}

function normalizeAbsolute(text: string): string {
  const windows = text.replace(WINDOWS_ABSOLUTE, (match) => {
    const boundary = match.search(/[A-Za-z]:/);
    if (boundary < 0) return match;
    return match.slice(0, boundary) + "<ABS_PATH>";
  });
  return windows.replace(POSIX_ABSOLUTE, (match, candidate: string) => {
    const head = match.slice(0, match.length - String(candidate).length);
    return head + "<ABS_PATH>";
  });
}

export function normalizeText(text: string, root: string): string {
  if (text === "") return text;
  let out = text.split(escapedRoot(root)).join(CAPTURE_ROOT_PLACEHOLDER);
  out = out.split(root).join(CAPTURE_ROOT_PLACEHOLDER);
  out = out.split(root.replace(/\\/g, "/")).join(CAPTURE_ROOT_PLACEHOLDER);
  out = normalizeAbsolute(out);
  out = out.replace(ISO_TIMESTAMP, "<TIMESTAMP>");
  out = out.replace(EPOCH_MILLIS, "<EPOCH_MS>");
  return out;
}
