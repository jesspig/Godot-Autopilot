import { describe, expect, test } from "bun:test";

import {
  extractCommandTokens,
  parseCommandArgs,
  parseGlobalOptions,
  resolveCommand,
  rootHelpText,
} from "../src/command-spec";
import { CliError, ExitCode } from "../src/errors";

function catchUsage(fn: () => unknown): CliError {
  try {
    fn();
  } catch (error) {
    expect(error).toBeInstanceOf(CliError);
    return error as CliError;
  }
  throw new Error("expected a CliError but none was thrown");
}

function parseLikeCli(argv: string[]) {
  const { tokens, indexes } = extractCommandTokens(argv);
  const rest = argv.filter((_, index) => !indexes.includes(index));
  const spec = resolveCommand(tokens);
  if (spec === undefined) throw new Error(`unresolved command: ${tokens.join(" ")}`);
  return parseCommandArgs(spec, rest);
}

describe("全局选项只由 command-spec 解析", () => {
  test("--quiet 不被识别，报用法错误", () => {
    const error = catchUsage(() => parseGlobalOptions(["--quiet", "ping"]));
    expect(error.code).toBe(ExitCode.Usage);
    expect(error.message).toContain("unknown option --quiet");
  });

  test("--force-any 被识别且 --force 仍给出迁移提示", () => {
    expect(parseGlobalOptions(["--force-any", "stop", "p1"]).options.forceAny).toBe(true);
    const error = catchUsage(() => parseGlobalOptions(["--force", "stop", "p1"]));
    expect(error.code).toBe(ExitCode.Usage);
    expect(error.message).toContain("--force-stop");
    expect(error.message).toContain("renamed");
  });

  test("公开帮助由 spec 生成且不含 --quiet 与 --port", () => {
    const help = rootHelpText();
    expect(help).not.toContain("--quiet");
    expect(help).not.toContain("--port");
    expect(help).toContain("--format <json>");
  });

  test("--pretty/--raw/--offline/--json 均归一", () => {
    const parsed = parseGlobalOptions(["--pretty", "--raw", "--offline", "--json", "ping"]);
    expect(parsed.options.pretty).toBe(true);
    expect(parsed.options.raw).toBe(true);
    expect(parsed.options.offline).toBe(true);
    expect(parsed.options.formatText).toBe("json");
  });

  test("寻址选项 --id/--project 仍识别，--port 给出迁移提示", () => {
    expect(parseGlobalOptions(["--id", "p1", "ping"]).options.id).toBe("p1");
    expect(parseGlobalOptions(["--project", "D:/proj", "ping"]).options.project).toBe("D:/proj");
    const error = catchUsage(() => parseGlobalOptions(["--port", "9527", "ping"]));
    expect(error.code).toBe(ExitCode.Usage);
    expect(error.message).toContain("--port 不再支持");
  });
});

describe("黄金用例：全局 flag 位置、别名、重复与冲突", () => {
  test("全局 flag 在命令前后等价", () => {
    const before = parseLikeCli(["--pretty", "editor", "status"]);
    const after = parseLikeCli(["editor", "status", "--pretty"]);
    expect(before.options["--pretty"]).toBe(true);
    expect(after.options["--pretty"]).toBe(true);
    expect((before as unknown as { optsPretty?: unknown }).optsPretty).toBeUndefined();
    expect(before.options.pretty).toBe(true);
    expect(after.options.pretty).toBe(true);
  });

  test("命令别名解析到同一 spec 并接受全局 flag", () => {
    const aliased = parseLikeCli(["--pretty", "projects"]);
    expect(aliased.spec.path).toBe("project.list");
    expect(aliased.options.pretty).toBe(true);
  });

  test("单值 flag 重复报用法错误，重复 tag 允许", () => {
    const error = catchUsage(() => parseGlobalOptions(["--id", "1", "--id", "2", "ping"]));
    expect(error.code).toBe(ExitCode.Usage);
    expect(error.message).toContain("specified more than once");
    const repeated = parseGlobalOptions(["--tag", "a", "--tag", "b", "--include", "x", "--include", "y", "ping"]);
    expect(repeated.options.tag).toEqual(["a", "b"]);
    expect(repeated.options.include).toEqual(["x", "y"]);
  });

  test("互斥 flag 仍由同一解析器拒绝", () => {
    const error = catchUsage(() => parseLikeCli(["editor", "stop", "id", "--force-stop", "--wait", "5"]));
    expect(error.code).toBe(ExitCode.Usage);
    expect(error.message).toContain("conflicts");
  });
});
