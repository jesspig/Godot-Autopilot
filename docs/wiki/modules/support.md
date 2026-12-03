---
type: 模块文档
title: 支撑模块
description: 编辑器 UI、技能书与通用工具库实现细节
tags:
  - 模块
  - UI
  - 工具库
timestamp: "2026-12-03T12:00:00+08:00"
resource:
  - src/ui/
  - src/util/
---


# 支撑模块（src/ui/、src/util/）

> 审计日期：2026-12-01（提示词与资源面已下线，见 [release-notes/0.3.6.md](../../release-notes/0.3.6.md)；技能书以 [skills.md](skills.md) 为权威页）

## 模块简介

下列模块不直接产生领域工具，而是为编辑器体验、技能书与工具层提供支撑：

- **UI**：底部日志面板（`GdaLogDock`）。
- **Util**：与工具层共享的纯工具件——Variant↔JSON 互转、BM25 检索、错误 JSON 构造、写后读回校验、场景路径解析、JSON 数值/几何/RID 辅助、进程内 RID 注册表、类型提示推断、GDScript 包装流水线、截图内容交付、Agent Skills 文档生成。

> 提示词与资源协议面已下线，当前仅保留工具调用单一入口；历史背景见 [release-notes/0.3.6.md](../../release-notes/0.3.6.md)。

## UI


### GdaLogDock（`gda_log_dock.cpp/hpp`）

`EditorDock` 子类，标题 "GDA Log"，默认停靠底部槽（`DOCK_SLOT_BOTTOM`），可关闭，最小高度 `DEFAULT_DOCK_HEIGHT = 200`：

- **布局**：VBoxContainer = `RichTextLabel`（threaded、BBCode、scroll_follow、可选择、段落上限 `LINE_LIMIT = 5000` 超限删首段）+ 底部 `HFlowContainer`（Clear 按钮、Collapse 切换按钮、Detail 切换按钮、Open Logs 按钮、Open Traces 按钮、Trace 切换按钮、搜索 `LineEdit`、类别 `OptionButton`、4 个级别过滤按钮）；日志行/detail/轨迹文本均先经 `util::escape_bbcode`（`[`/`]` 转义为 `[lb]`/`[rb]`）再用 `append_text` 写入，避免内容被当作 BBCode 渲染
- **Detail 切换**：toggle 按钮（默认关）控制每条消息下是否缩进显示 `LogEntry.detail` 诊断行；`show_detail_` 变更触发 `_rebuild_log()` 全量重建
- **Open Logs / Open Traces**：`_on_open_logs()` 与 `_on_open_traces()` 分别把 `LogPersist::log_dir()`（`<集中根>/projects/<项目名>-<路径哈希前 8 位>/logs`）与 `LogPersist::trace_dir()`（`<集中根>/projects/<项目名>-<路径哈希前 8 位>/traces`）经 `ProjectSettings::globalize_path` 转绝对路径后 `OS::shell_open`；失败记 System 错误日志
- **Trace 视图**：toggle 按钮（默认关）切换「按 trace 查看」视图——人类日志行在 `entry.trace_id` 非空时追加可点击 `[trace]` 标记（`push_meta` + `meta_clicked`），点击后按该 trace_id 调用 `TraceRecorder::query_by_trace` 渲染结构化事件列表
- **ui_action 埋点**：清空/折叠/Detail/Open Logs/Open Traces/Trace/过滤/搜索等交互回调发 `monitor::ui_action`
- **过滤**：4 个级别按钮（Debug/Info/Warning/Error，图标 `Debug`/`Popup`/`StatusWarning`/`StatusError`，按钮文本显示各级计数）；类别下拉 All/System/Transport/Tools/Resources/Prompts；搜索为大小写不敏感子串（`findn`），同时匹配 message 与 detail；判定在 `_check_display`
- **时间前缀（Show timestamps）**：配置面板 "Show timestamps" 开关（默认开启，持久化在集中根下全局级 `config.json`（`<集中根>/config.json`，默认 `~/.godot-autopilot/config.json`；新路径缺该键时回退读旧 `user://godot_autopilot/config.json`）的 `show_time` 键）控制每条日志的 `[HH:MM:SS]` 前缀（本地时、时分秒）；折叠重复日志时，除条数 `(N)` 前缀外**始终**显示最新一条的 `[HH:MM:SS]`，不受总开关控制
- **折叠**：`collapse` 开关，按消息聚合相同文本并显示 `(N)` 次数前缀；折叠模式改动触发全量重建
- **主题**：`_update_theme()` 从编辑器主题取 `error_color`/`warning_color`/`font_color`（无则回退硬编码色）、`output_source*` 字体族、各按钮图标；`NOTIFICATION_ENTER_TREE`/`NOTIFICATION_THEME_CHANGED` 时刷新
- **日志来源**：构造时取 `LogSystem::instance()` 指针；`poll_new_entries()` 经 `query_from(last_index_)` 增量拉取（`main.cpp:_process` 每帧调用）；`refresh()`/`_rebuild_log()` 全量重建；`_on_clear()` 只清显示，并把 `last_index_` 推进到 `log_system->next_index()`（不删 LogSystem 缓冲）


### 技能书内容（\`skills/\`）

技能书结构为 **1 张入口卡 + 23 篇 references**（\`skills/\` 下共 24 个 \`.md\`，其中 8 篇为 recipe），构建期由 [\`tools/embed_skills.ts\`](../../../tools/embed_skills.ts) 嵌入生成头；CLI 侧通过 \`cli/assets/skills.json\` 内置同一份内容，\`gda install skills [--prune]\` 安装/清理，\`gda skills list|show\` 读取。权威页见 [skills.md](skills.md)；测试计数见 [测试体系](../tests.md)。
## Util

### VariantJson（`variant_json.cpp/hpp`）

静态方法 `serialize(Variant) → JsonValue`、`deserialize(JsonValue, type_hint = "") → Variant`、`deserialize_strict(JsonValue, type_hint) → Variant`（09-13 下午新增：命中的类型走严格形状校验，违规抛 `std::runtime_error`；未命中类型退回 `deserialize`）。AGENTS.md 标注的 "`VariantJson::serialize/deserialize` 用于 `godot::Variant ↔ util::JsonValue` 互转" 与实现一致。

**serialize 类型覆盖**（switch 全量分支，另加特例）：

| 类型组 | JSON 形态 |
|---|---|
| NIL / BOOL / INT / FLOAT / STRING | null / bool / number / string |
| VECTOR2/2I/3/3I/4/4I | `{x,y,z,w}` |
| RECT2 / AABB | `{position:{...}, size:{...}}` |
| PLANE | `{normal:{x,y,z}, d}` |
| QUATERNION | `{x,y,z,w}` |
| TRANSFORM2D / PROJECTION | `{columns:[[...]]}`（3/4 列） |
| BASIS | `{rows:[[...]]}` |
| TRANSFORM3D | `{basis:{rows}, origin}` |
| COLOR | `{r,g,b,a}` |
| STRING_NAME / NODE_PATH | 字符串 |
| RID | `{"id": N}`（**注意：并非 number**，见不一致点） |
| OBJECT | `{"class": ..., 属性...}`：跳过下划线开头/`script`/非 `PROPERTY_USAGE_STORAGE`/GROUP/SUBGROUP/CATEGORY 属性；实例 ID 环检测（路径环，允许 DAG 共享）→ `"[<circular ref>"`；深度超 32 → `"[depth exceeded]"` |
| CALLABLE / SIGNAL | `{object_id, object_id_str, method\|signal}` |
| DICTIONARY / ARRAY | object / array 递归 |
| PACKED_*_ARRAY（10 种） | 数组（byte→int；string 为字符串数组；vector2/3/color/vector4 元素为对象） |
| 其余 | `str_from_variant` 兜底 |

**deserialize 两条路径**：
- `type_hint` 非空 → `parse_type_hint`（约 50 个别名，含 snake_case 与紧凑别名如 `stringname`/`dict`/`packedbytearray`，大小写不敏感）→ `deserialize_typed`（覆盖全部值类型 + OBJECT + RID；**RID 只回空 Variant**）；hint 不是类型名时：字符串 → `ResourceLoader.load(path, type_hint)`（失败写 Resources 类别 Warning 日志）；对象 → `deserialize_as_object`（**09-13 起先识别 `__node_ref__` 并解析为编辑场景内节点引用，解析失败返回空 Variant 而非实例化游离节点**；否则 `ClassDB.instantiate` + `get_property_list` 元数据按属性类型反序列化 + 嵌套 `class` 递归，`class` 字段本身跳过）
- 无 type_hint → `deserialize_inferred`：按 JSON 值类型推断；对象特例识别 `__node_ref__`（共用 `try_deserialize_node_ref`：经 `EditorInterface` 取编辑场景根、上溯到顶再 `get_node_or_null`）、`object_id_str`（stoll 解析失败写 System 类别 Warning 日志）/`object_id`（`ObjectDB::get_instance`）；否则递归为 Dictionary

**deserialize_strict 严格形状（09-13 下午新增；09-14 增补 Vector2/2i；09-29 补齐 Plane 与分量分支）**：Rect2/Rect2i 的 `size` 必须为对象且提供 `w`+`h`（或别名 `x`+`y`；同轴两种拼写并存且值不同即报 conflict），`position` 可省（默认 0）；AABB 的 `size` 需 `w`+`h`+`d`（或 `x`+`y`+`z`）；Transform2D 必须提供 `columns`（≥3 列、每列 ≥2 数字）；Transform3D 必须提供 `basis.rows`（≥3 行、每行 ≥3 数字）；Vector2/Vector2i 必须为 `{x,y}` 对象，数组输入报 `invalid Vector2: expected a JSON object, e.g. {"x":0,"y":0}`（此前数组静默写 0）；Plane 接受 `{normal:{x,y,z},d}` 与顶层 `{x,y,z,d}` 两种形状（缺字段或混用两种形状报错；零法线且 `d`≠0 报错并点名 `WorldBoundaryShape3D`/Jolt）；Vector3/Vector3i/Vector4/Vector4i/Quaternion/Color 分量字段必填（缺字段报错）；Basis/Projection 保持 `rows`/`columns` 形状并逐分量校验；其余类型透传 `deserialize`。接入方：`property_set`/`create_scene_node`（09-13 起）与 `set_resource_property`（09-14 起），09-29 起 `build_nodes_from_spec` 的 dry_run 走同一转换链。

数值读取使用宽容辅助 `as_int64/as_double`（int/double 互转，非数字回默认 0）。`COLOR` 的 `a` 缺省 1.0。

### Bm25Index（`bm25_index.cpp/hpp`）

工具检索索引（`search_tools` 元工具的后端，`ServerContext` 持有一个实例）。`add_entry(name, description, category, tags)` 将四者拼接后预分词存入 `Document`。

| 参数/要点 | 值/行为 |
|---|---|
| K1 / B | `1.5` / `0.75`（`static constexpr`） |
| tokenize | ASCII 段按 `isalnum` 切分转小写；**CJK 码点（08-24 起）逐字收集后输出 bigram**（`bm25_index.cpp`，覆盖 0x3400-0x4DBF/0x4E00-0x9FFF/0xF900-0xFAFF 三块），中文查询可用；无词干化、无停用词 |
| IDF | `ln(1 + (N − df + 0.5) / (df + 0.5))`，df 按候选集内文档去重计数 |
| 长度归一 | `avg_dl` 为全库平均 token 数（含候选外文档），下限 1.0 |
| 过滤 | `category` 相等 + `tags` 全包含（原始字符串精确匹配） |
| 特例 | 空文本 + category → 返回该类别全部条目（score 0）；查询文本压平后是名称子串 → **+2.0 加分**；仅 `score > 0` 的条目返回 |
| 截断/排序 | 按 score 降序，截断 `max_results`（默认 10） |
| 线程安全 | 内部 `mutable std::mutex` 保护 add/search/clear/size |

### error_util（`error_util.cpp/hpp`，命名空间 `godot_autopilot::util`）

| 函数 | 形态 |
|---|---|
| `error_json(msg)` | `{"error": msg}`——与 AGENTS.md "领域工具返回 `{"error": "消息"}` JSON" 一致 |
| `ok_result(value)` | `{"result": value}` |
| `error_detail(fact, position, expected, action)` | `error_json(fact + " — position: " + ... + " — expected: " + ... + " — action: " + ...)`（分隔符为 em dash `—`） |
| `to_std(String)` | Godot String → UTF-8 `std::string` |

### readback_util（`readback_util.cpp/hpp`）

`check_readback(expected_value, old_value, actual_value, out_detail, type_sensitive = false) → ReadbackStatus`：基础路径以 `VariantJson::serialize(...).Dump()` 字符串相等比较读回结果。`type_sensitive=true` 时（09-13 下午起值类型同样启用，`property_ops`/`resource_ops` 与运行时 eval `set_property` 均传入）：
- **16 类值类型**（Vector2/2i、Rect2/2i、Vector3/3i、Transform2D、Vector4/4i、Plane、Quaternion、AABB、Basis、Transform3D、Projection、Color）按分量近似比较（1e-5 相对 + 1e-6 绝对）——匹配返回 `MATCHED`；回读仍等于旧值判 `REJECTED`（"设置未生效"）；被引擎调整判 `CONVERTED`（附 warning）
- **Object/数组形态判定**——期望 OBJECT 而回读非对象、期望非空数组而回读为空、或数组元素由非 nil 变 nil 时判 `REJECTED`（`property rejected: value not applied (...)` 文案）

| 状态 | 判定 | detail |
|---|---|---|
| `REJECTED` | expected 非 nil 而 actual 为 nil；`type_sensitive` 形态未通过（对象/数组）；值类型不一致或近似比较不通过且回读等于旧值 | "property rejected: ..." / "value not applied: property stayed at old value (...)" |
| `MATCHED` | 两 dump 相等，或值类型分量近似相等 | "value matches expected" |
| `NOOP` | 通用路径下与 old_value dump 相等（值类型路径先经近似比较判 `MATCHED`） | "value already at target (default)" |
| `CONVERTED` | 其余（引擎调整了值） | "engine adjusted value: <expected> -> <actual>" |

用途：属性写入后的读回校验（`property_ops.cpp:695,1069` 传 `type_sensitive`、`resource_ops.cpp:2828`、`runtime/game_bridge_eval.cpp:384`），区分"被拒/命中/本就在目标/引擎换算"；`property_ops` 对 REJECTED 还会尝试恢复旧值并把恢复结果写入错误文案（09-13 起）。

### scene_path.hpp（header-only，命名空间 `godot_autopilot::util`）

| 函数 | 行为 |
|---|---|
| `scene_path_hint(root)` | 无根 → `"当前没有可编辑的场景根节点"`；有根 → 输出根名及合法路径写法提示（`根名/子路径`、`/root/根名/子路径`、`子路径`） |
| `strip_leading_segment_if(path, segment)` | 若 path 恰为 segment 则清空；否则去掉 `segment/` 前缀 |
| `resolve_scene_node(path_str, scene_root, out_hint)` | 依次剥前导 `/`、`root`、根节点名三段后 `get_node_or_null`；且校验结果在 `scene_root` 子树内（parent 链上溯）；失败经 `out_hint` 输出提示并返回 nullptr |

消费方：12 个模块共 32 处调用（scene_ops 6、property_ops 7、script_ops 5、animation_ops 5 等；节点路径参数解析的统一入口）。

### json_godot.hpp（header-only，命名空间 `godot_autopilot::util`，08-22 新增）

| 函数 | 行为 |
|---|---|
| `json_number(value, fallback)` | `JsonValue*` 宽容取数（int/double 统一转 double，缺失/非数字回 fallback）——64 处外部调用（另 `json_godot.hpp` 内部复用 9 处），数值三元式的收敛点 |
| `json_to_vec2/vec3/rect2/color(j)` | JSON 对象 → Godot 几何类型（缺字段默认 0，color 的 a 缺省 1.0 由调用方处理） |
| `vec2_to_json/vec3_to_json(v)` | Godot 向量 → `{x,y[,z]}` 对象 |
| `rid_from_json/rid_to_json(…)` | RID ↔ `{"rid": <int64>}`（底层 `UtilityFunctions::rid_from_int64`） |

消费方：audio/environment/nav/physics/render/spriteframes 等 ops（数值读取与几何参数解析、RID 互转的共享实现）。

### rid_registry.hpp（header-only，命名空间 `godot_autopilot::util`，08-22 新增）

- `class RidStore`：`std::unordered_map<int64_t, godot::RID>` 句柄↔RID 双向映射并保活。
- `template <typename Domain> RidStore &rid_store()`：按域标签取独立实例（physics 与 text 各自命名空间互不串号）。
- `template <typename Domain> RID resolve_rid(args, key)`：从工具参数解析整数 id 并查表，未命中返回空 `RID`（由调用方检查 `is_valid()` 后报错，如 `physics_ops.cpp:189`）。

消费方：physics_ops、text_ops。

### type_hint.hpp（header-only，命名空间 `godot_autopilot::util`，08-22 新增）

- `infer_type_hint(dict, …)`：从参数字典推断 Variant 反序列化所需的 type_hint 字符串（供 `VariantJson::deserialize` 第二参）。
- `parse_type_hint_int(text, out)` / `struct ArrayElementHint{known, type, hint, hint_string}` / `parse_array_element_hint(prop_info)`（09-13 新增）：从属性元数据的 `hint_string`（`PROPERTY_HINT_TYPE_STRING` 形如 `type/hint:class`）解析数组元素类型/hint/类名，供 `property_ops` 的数组逐元素转换构建 typed array；无法解析返回 `std::nullopt`（`known=false` 表示类型 id 越界）。

消费方：property_ops（含数组元素转换）、resource_ops。

### gdscript_wrap.hpp（header-only，命名空间 `godot_autopilot::util`，08-22 新增；09-29 扩展为三通道统一包装层）

GDScript 包装流水线共享件（`code_execute`、`execute_script`、游戏侧 `execute_game_script` 共用同一包装与行映射）：

| 符号 | 说明 |
|---|---|
| `MAX_CAPTURE_BYTES = 8192` | 输出截断上限常量 |
| `NODE_NOT_FOUND_HINT` | 节点路径错误提示常量（指导用 `SceneRoot.get_node(...)`） |
| `truncate_capture_text(text)` | 超 8192 字节截断 |
| `wrap_bare_body(source, entry, inject_line, single_expression_auto_return)` | 裸语句/单表达式包装为 `@tool extends Node` + `func <entry>()`，返回 `WrapResult{ok, wrapped, header_lines, error, mode}`；`single_expression_auto_return=false`（`code_execute` 口径）时不自动 `return`，须显式 `return` |
| `wrap_whole_script(source, entry)` | 多函数模式：源码原样保留，要求存在 `func <entry>()` 入口 |
| `map_error_line_numbers(text, offset)` | 编译/运行错误行号回映射，offset 取 `header_lines + 1`（三通道统一，`execute_script` 09-29 起启用行映射） |
| `compose_compile_failure_message(...)` | 编译失败消息拼装（错误文本 + wrapped source） |
| `strip_extends_lines / has_top_level_func_def / defines_function_named / is_single_expression` | extends 剥离与包装模式判定 |
| `IndentStyle / scan_indent_style / indent_prefix / reindent_lines` | 包装时缩进风格探测与重排 |

### project_path.hpp（header-only，命名空间 `godot_autopilot::util`，09-02 新增）

工程资源路径规范化与边界校验的单一入口：`normalize_project_path(raw, allow_user, allow_root = true)` 返回 `ProjectPath{value, error}`——反斜杠归一为 `/` 后词法消解，拒绝 `..` 路径穿越；绝对路径经 `ProjectSettings` 定位工程根做大小写不敏感前缀校验，工程外报错；scheme 仅 `res://`/`user://`（`user://` 受 `allow_user` 开关控制），未知 scheme 报错；`allow_root = false` 时拒绝命名空间根本身。失败返回结构化 `error`，不以空路径兜底。消费方：`text_ops`/`resource_ops` 全量入口（边界要求见 [../security_contract.md](../security_contract.md)）。

### resource_fs.hpp（header-only，命名空间 `godot_autopilot::resource_fs`，09-29 新增）

资源写盘路径的共享小工具，供多个写盘模块复用：

| 函数 | 行为 |
|---|---|
| `is_resource_root_dir(dir)` | 判定 `res://`/`user://` 命名空间根本身（含缺斜杠变体与空串），避免把根目录当可创建目录 |
| `parent_directory_of(path)` | 经 `String::get_base_dir()` 求父目录 |
| `ensure_parent_directory(path, out_created, out_error)` | 父目录为命名空间根时直接成功；存在即成功；缺失则 `make_dir_recursive_absolute`，失败返回结构化 error |

消费方：`theme_ops::persist_theme`（主题落盘父目录）、`resource_ops::is_filesystem_root_dir`（save 根判定）、`script_ops::create_script`（父目录创建失败不再被吞、直接报错）。

### scene_verify（`scene_verify.cpp/hpp`，命名空间 `godot_autopilot::scene_verify`；09-29 起核验口径为"可落盘集合"）

内存场景树与落盘 `.tscn` 文本的只读比对件，只统计会写入 `.tscn` 的部分（节点 `owner == 场景根`，根自特判；子场景实例内部节点与连接不落盘）：

- `collect_memory_paths` 收集可落盘相对路径（根记为根名，子树路径统一加根名前缀）；`collect_inherited_paths` 收集不落盘的继承节点路径；`count_memory_connections(root, out_inherited)` 只数两侧都可落盘的连接、继承连接经 `out_inherited` 返回（死代码 `count_memory_nodes` 已删除）
- `parse_tscn_paths` 解析 `[node name=".." parent=".."]` 节重建相对路径清单（无 `parent` 即根，`parent="."` 挂根下，`out_count` 为 `[node]` 节总数含根）；`count_tscn_connections` 数 `[connection]` 节
- `compare_tree_with_text` 只读比对：`VerifyResult` 含 `memory_nodes`/`disk_nodes`/`memory_connections`/`disk_connections` 与 `inherited_nodes`/`inherited_connections`（继承计数不参与 match）、`inherited_paths`（上限 `kMaxMissingPaths = 50`，超限记 `inherited_truncated`）；无真缺失（`missing_paths` 仅真缺失，`missing_truncated` 同限）且可落盘节点/连接计数相等且内存节点数 > 0 时 `match`；`compute_hash` 为真时才计算哈希（默认轻量计数）
- 哈希取舍：仓内无现成哈希工具时使用 FNV-1a 64 位（无外部依赖）；`extract_attr` 提取 `attr="value"` 不支持转义引号（节点名极少含引号）
- `read_text_file` 经 `FileAccess` 读取 `res://` 文本，失败时 `ok=false`（路径边界见 [../security_contract.md](../security_contract.md)）
- 消费方：`editor_ops` 的 `save_editor_scene[_as]` 保存回执与只读 `verify_scene_saved`；失配等多项告警以分号拼接在 `warning` 中，不再互相覆盖。


### inline_resource_json.hpp（header-only，命名空间 `godot_autopilot::util::inline_resource`）

内联资源描述的纯形状判定件（仅依赖 `util::JsonValue`）：

- `inspect(value)` → `Description{shape, type, has_properties}`：`shape` 三态——`not_inline`（非对象或无 `type` 字段）、`inline_description`（有 `type` 字符串）、`invalid_properties`（有 `type` 但 `properties` 不是对象）。
- `nested_depth(value)`：递归求嵌套深度，数组取元素最大深度、对象逐键取最大深度；命中 `inline_description` 时深度 +1（`type` 键自身不计）。嵌套上限常量 `kMaxDepth = 4`。

消费方：`property_ops` 的内联资源（`{"type": "RectangleShape2D", "properties": {...}}`）形状与嵌套深度判定。

### owned_exception.hpp（header-only，命名空间 `godot_autopilot`）

自持消息的异常类型：以成员 `std::string message_` 自持消息并覆写 `what()` 返回 `message_.c_str()`，派生自 `std::runtime_error`／`std::invalid_argument`。

- `using RuntimeError = detail::OwnedMessageException<std::runtime_error>`
- `using InvalidArgument = detail::OwnedMessageException<std::invalid_argument>`

存在原因：MSVC STL 的 `runtime_error(const std::string&)` 只把 `c_str()` 转交 `exception(const char*, int)`，后者原样保存指针、不做拷贝，消息临时量在 throw 完整表达式结束即销毁、`what()` 随之野悬（libstdc++/libc++ 会拷贝消息，故仅 Windows 复现）。用本类型抛动态消息，既有 `catch (const std::runtime_error&)` 捕获点与 `EXPECT_THROW(..., std::runtime_error)` 断言无需改动。详见 [工程约定](../conventions.md)「错误模式」。

### 单元测试 单测意图备忘（core/util 注释清理批，2026-09-19）

以下口径原以源码整行注释形式存在，随"不写注释"约定移入此处；测试文件本批仅删除注释行，逻辑与断言未动（`git diff` 无新增行）：

- 键名判定两侧同一口径（`keycode_alias_test.cpp`）：编辑器侧与游戏侧运行时（`src/runtime/game_bridge_input.cpp:33` 有同名判定函数）共用同一判定，裸名/`KEY_` 前缀（大小写不敏感）与数字码字符串解析到同一键码
- 脚本新鲜度数值契约（`script_freshness_test.cpp`）：godot-cpp 缺省 `CacheMode = 1`（REUSE，命中缓存直接返回旧实例、不读盘），从磁盘刷新必须显式传 `0`（IGNORE）；只读工具 `fresh` 参数只认字面 `true`，缺省保持 REUSE 语义
- UID 写选择（`uid_guard_test.cpp`）：按 ResourceUID 表成员决定——已在表中的 id 更新、表外 id 注册（对应 `add_id`/`set_id` 选择）
- 变量串联（`batch_refs_test.cpp`）：`$prev`、`$steps[N].result`/`$steps[N].error` 整字符串精确替换，错误前缀 `unresolvable reference`
- 组合调用：工具内嵌套调用有最大深度限制，超限返回结构化 error；导出分支由代码审查覆盖。

## 与现有文档的不一致点

| 文档 | 声称 | 代码事实 | 判定 |
|---|---|---|---|
| AGENTS.md | `VariantJson::serialize/deserialize` 用于 Variant ↔ JsonValue 互转 | 完全一致（另含 OBJECT 环检测/深度上限/对象反序列化等扩展） | 一致 ✓ |

## 相关页面

- 入口与生命周期（ServerContext 注册顺序、`_process` 排空/轮询）：[../modules/entry_runtime.md](../modules/entry_runtime.md)
- 消费方——`search_tools`（Bm25Index）与属性/场景/资源/脚本工具（VariantJson、readback、scene_path）：[../modules/tools_ops_b.md](../modules/tools_ops_b.md)
- 基础设施（LogSystem、CommandQueue、ServerContext）：[../modules/core.md](../modules/core.md)