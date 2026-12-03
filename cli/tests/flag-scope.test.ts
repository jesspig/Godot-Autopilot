import { describe, expect, test } from "bun:test";

import {
  buildManifest,
  COMMAND_SPECS,
  FLAG_MIGRATIONS,
  findSpec,
  globalFlags,
  parseCommandArgs,
  parseGlobalOptions,
  rootHelpText,
} from "../src/command-spec";
import { CliError, ExitCode } from "../src/errors";

function spec(path: string) {
  const found = findSpec(path);
  if (found === undefined) throw new Error(`missing spec: ${path}`);
  return found;
}

function catchUsage(fn: () => unknown): CliError {
  try {
    fn();
  } catch (error) {
    expect(error).toBeInstanceOf(CliError);
    return error as CliError;
  }
  throw new Error("expected CliError but none was thrown");
}

const REMOVED_FLAGS = ["--direct", "--input", "--async"];

describe("Flag 作用域与已退役 flag 删除", () => {
  test("已退役 flag 不再被全局解析", () => {
    for (const removed of REMOVED_FLAGS) {
      expect(catchUsage(() => parseGlobalOptions([removed, "value", "ping"])).code).toBe(ExitCode.Usage);
      expect(globalFlags().some((flag) => flag.name === removed)).toBe(false);
    }
  });

  test("帮助文本不暴露已退役 flag", () => {
    const help = rootHelpText();
    for (const removed of REMOVED_FLAGS) {
      expect(help).not.toMatch(new RegExp(`(^|\\s)${removed}(?=\\s|$)`));
    }
    expect(rootHelpText()).not.toContain("--force ");
    expect(rootHelpText()).not.toContain("--all ");
    expect(rootHelpText()).not.toContain("--probe ");
  });

  test("命令 spec 不声明已删除 flag", () => {
    for (const entry of COMMAND_SPECS) {
      for (const flag of entry.flags) {
        expect(REMOVED_FLAGS).not.toContain(flag.name);
      }
    }
  });

  test("--port 只保留迁移提示，不出现在帮助、flag 清单与 manifest", () => {
    expect(rootHelpText()).not.toContain("--port");
    expect(globalFlags().some((flag) => flag.name === "--port")).toBe(false);
    for (const entry of COMMAND_SPECS) {
      expect(entry.flags.some((flag) => flag.name === "--port")).toBe(false);
    }
    const manifest = buildManifest();
    for (const entry of manifest.commands) {
      for (const flag of entry.flags) expect(flag.name).not.toBe("--port");
    }
    expect(manifest.flag_migrations.some((migration) => migration.from === "--port")).toBe(false);
    expect(catchUsage(() => parseGlobalOptions(["--port", "9527", "ping"])).message).toContain("--port 不再支持");
  });

  test("--json 归一为 --format json 兼容 alias", () => {
    const options = parseGlobalOptions(["--json", "ping"]).options;
    expect(options.formatText).toBe("json");
  });

  test("--tag/--include 可重复，单值 flag 重复报错", () => {
    const repeatedOptions = parseGlobalOptions(["--tag", "a", "--tag", "b", "--include", "x", "--include", "y", "ping"]).options;
    expect(repeatedOptions.tag).toEqual(["a", "b"]);
    expect(repeatedOptions.include).toEqual(["x", "y"]);
    expect(catchUsage(() => parseGlobalOptions(["--id", "1", "--id", "2", "ping"])).message)
      .toContain("specified more than once");
    expect(parseGlobalOptions(["--args-file", "-", "batch"]).options.argsFile).toBe("-");
  });

  test("命令局部 flag 由 spec 校验：tool.call 拒绝已退役 flag", () => {
    for (const removed of REMOVED_FLAGS) {
      const args = [removed, "x"];
      expect(catchUsage(() => parseCommandArgs(spec("tool.call"), ["tool", ...args])).code)
        .toBe(ExitCode.Usage);
    }
  });

  test("多义 flag 已按命令拆分", () => {
    expect(parseCommandArgs(spec("editor.stop"), ["id", "--force-stop"]).options["--force-stop"])
      .toBe(true);
    expect(catchUsage(() => parseCommandArgs(spec("editor.stop"), ["id", "--force"])).code)
      .toBe(ExitCode.Usage);
    expect(parseCommandArgs(spec("editor.list"), ["--probe-port", "9527"]).options["--probe-port"])
      .toBe("9527");
    expect(catchUsage(() => parseCommandArgs(spec("editor.list"), ["--probe", "9527"])).code)
      .toBe(ExitCode.Usage);
    expect(parseCommandArgs(spec("docs.clear"), ["--all-buckets", "--force-clear"]).options["--all-buckets"])
      .toBe(true);
    expect(parseCommandArgs(spec("skills.show"), ["name", "--skill-file", "ref.md"]).options["--skill-file"])
      .toBe("ref.md");
    expect(parseCommandArgs(spec("trace.export"), ["--export-format", "otlp"]).options["--export-format"])
      .toBe("otlp");
  });

  test("全局 flag 清单与迁移表一致", () => {
    const names = globalFlags().map((flag) => flag.name);
    expect(names).toContain("--format");
    expect(names).toContain("--json");
    expect(names).toContain("--tag");
    expect(names).toContain("--include");
    for (const removed of REMOVED_FLAGS) expect(names).not.toContain(removed);
    const migrations = FLAG_MIGRATIONS.map((entry) => entry.from);
    for (const removed of REMOVED_FLAGS) expect(migrations).toContain(removed);
  });
});
