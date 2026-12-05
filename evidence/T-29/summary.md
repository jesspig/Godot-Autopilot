# T-29 / CR-13 主线程守卫通用覆盖

## 改了什么

- `tests/guard/main_thread_guard.ts`：`GODOT_API_PATTERNS` 从 17 符号白名单改为通用规则 `\bgodot::[A-Za-z_]\w*`；`buildScopes` 修复全限定定义与命名空间前缀重复叠加；`runSelfTests` 新增 6 项反例。
- `src/core/observability/log_persist.cpp`：`PruneEntry::name` 与 `prune_persist_dir` 参数的 `godot::String` 改为 `std::string`，同步调用点与 `path_join`；消除 2 处非函数作用域命中。
- `docs/wiki/tests.md`：守卫描述同步为通用规则。

## 为什么

D-01 已接受删除 HTTP 传输，T-02 完成后 `http_transport.cpp` 的 15 行真阳性消失；剩余漏检由白名单与声明型边界造成。零新增豁免，不放宽安全姿态。

## 验证证据

- `bun tests/guard/main_thread_guard.ts` → `main-thread-guard OK`，EXIT=0。
- `bun tests/guard/main_thread_guard.ts --self-test` → `main-thread-guard self-test OK`，EXIT=0（覆盖 TCPServer、声明型 String、非豁免函数、多行豁免体、全限定定义）。
- 前置：`git grep http_transport src cli cmake tests docs` 零命中（T-02 归并后）。

## 遗留

无。
