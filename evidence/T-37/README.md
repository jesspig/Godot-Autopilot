# T-37 最终回归证据

## 执行环境

- 工作目录：`C:\Users\jesspig\Documents\Projects\VibeCoding\Godot-Autopilot\.worktrees\wt-j2-regression`
- 执行时间：2026-12-01（Asia/Shanghai）
- 说明：本任务为只读验证；未修改源码、测试或规划文件。所有原始 stdout/stderr 见 [commands.log](commands.log)，结构化记录见 [raw-results.json](raw-results.json)。

## 命令与退出码汇总

| # | 命令 | 退出码 | 结果 |
| --- | --- | --- | --- |
| 1 | `cmake --preset debug` | **1** | 失败：编译器可用性检查失败 |
| 2 | `cmake --build --preset debug` | **1** | 失败：`build.ninja` 不存在（configure 未完成） |
| 3 | `ctest --preset debug` | 0 | **空绿**：`No tests were found!!!`，无测试实际执行 |
| 4 | `bun test cli/tests` | **1** | 失败：581 项中 558 pass / 22 skip / 1 fail |

**AC-37 未达成**：四条命令未全绿；`ctest` 的 0 退出码不代表测试通过，因为没有测试被构建和发现。

## 关键输出

### 1. `cmake --preset debug`

- 自动探测编译器：`clang-cl (C:/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/Llvm/x64/bin/clang-cl.exe)`，Clang 22.1.3（MSVC-like）。
- `Detecting C compiler ABI info - failed`；`Check for working C compiler ... - broken`。
- `CMake Error at C:/Program Files/CMake/share/cmake-4.4/Modules/CMakeTestCCompiler.cmake:65 (message)`（见 `commands.log` 中该命令 stderr 第 1 行）：
  - `lld-link: error: could not open 'kernel32.lib': no such file or directory`
  - 同类缺失还包括 `user32.lib`、`gdi32.lib`、`shell32.lib`、`ole32.lib`、`uuid.lib`、`advapi32.lib`、`msvcrtd.lib`、`oldnames.lib` 等 Windows SDK / MSVC CRT 库。
  - `ninja: build stopped: subcommand failed.`
  - `CMake will not be able to correctly generate this project.`（调用栈 `CMakeLists.txt:40 (project)`）
- 原因判断：当前环境的 clang-cl / lld-link 未找到 Windows SDK 与 MSVC CRT 库路径，属本机构建工具链环境缺失，不是源码编译错误。configure 未生成测试目标。

### 2. `cmake --build --preset debug`

- `ninja: error: loading 'build.ninja': The system cannot find the file specified.`
- 这是第 1 步 configure 失败的直接后果，未进行任何编译。

### 3. `ctest --preset debug`

```text
Test project C:/Users/jesspig/Documents/Projects/VibeCoding/Godot-Autopilot/.worktrees/wt-j2-regression/build/debug
No tests were found!!!
```

- 退出码 0 但执行 0 个测试；不可作为回归通过证据。

### 4. `bun test cli/tests`

- `bun test v1.4.5 (a7733435c)`
- 汇总（见 `commands.log` 中该命令 stderr 尾部）：

```text
1 tests failed:
(fail) list 合并插件索引 > 按 startedAt 降序排列在 CLI 条目之后 [5446.87ms]
  ^ a beforeEach/afterEach hook timed out for this test.

 558 pass
 22 skip
 1 fail
 6846 expect() calls
Ran 581 tests across 71 files. [127.59s]
```

- 同文件相邻用例 `合并 CLI registry 与插件索引并标注 source/live`、`pid 或 port 与 CLI 条目重复时保留 CLI 条目` 均通过，失败点在 `cli/tests/list.test.ts` 的「按 startedAt 降序排列在 CLI 条目之后」。
- 失败现场还有一行 `killed 3 dangling processes`，随后报告 `a beforeEach/afterEach hook timed out for this test`。
- 原因判断：该用例耗时 5.4 秒且 beforeEach/afterEach hook 超时，疑似测试夹具/进程清理在该本机环境下超时；未进一步重跑或改测试（验证型任务，不改测试）。

## 失败用例与原因清单

| 命令 | 失败项 | 原因 |
| --- | --- | --- |
| configure | C 编译器可用性检查 | clang-cl/lld-link 找不到 `kernel32.lib` 等 Windows SDK/MSVC 库；工具链环境缺失 |
| build | `ninja: loading 'build.ninja'` | configure 未成功，无构建文件 |
| ctest | 无测试执行 | 未构建测试目标；0 退出码为“无测试”而非“全绿” |
| bun test | `list 合并插件索引 > 按 startedAt 降序排列在 CLI 条目之后` | beforeEach/afterEach hook 超时（5.45s），伴随 `killed 3 dangling processes`；本机测试夹具清理超时 |

## 未执行项与遗留问题

- 任务文档 T-37 步骤 2 提及 `bun test cli/tests devtools`，但父任务明确限定为 `bun test cli/tests`，故本次只执行后者；`devtools` 未纳入本次验证。
- 任务文档 T-37 步骤 3 的三条端到端命令（`scene tree --max-depth`、`call code_execute` 确认、`stop` 陈旧登记拒绝）不在父任务给出的四条命令清单内，且需要运行中的编辑器/Godot 环境；本次未执行，无法给出该三条结果。
- 本工作树内不存在 `.handoff/` 目录；必读的 T-37 与 CODE_REVIEW.md 是从主工作树只读获取的，未写入或修改。
- 待主代理处理：修复/提供包含 Windows SDK 与 MSVC CRT 库的构建环境后重跑 configure/build/ctest；确认 `list.test.ts` 的 hook 超时是否为本机偶发并决定是否重跑。

