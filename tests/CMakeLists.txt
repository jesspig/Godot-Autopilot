# ====================================================================
# GDA 测试基础设施 (由根 CMakeLists.txt 在 GDA_ENABLE_TESTS=ON 时引入)
# 编译器探测/编译选项/C++17 已在根 CMakeLists.txt 完成, 测试目标继承。
# ====================================================================

# ── googletest (v1.15.2 / b514bdc, third_party submodule) ──
# gda_require_submodule 与 GDA_THIRD_PARTY_DIR 由根 include(Dependencies) 提供。
# 若上游依赖已先声明 googletest，此处跳过避免重复声明。
if(NOT TARGET GTest::gtest_main)
    gda_require_submodule(googletest)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
    add_subdirectory("${GDA_THIRD_PARTY_DIR}/googletest" "${GDA_SUBMODULE_BIN_DIR}/googletest")
endif()

include(GoogleTest)

# 源码守卫与 CLI 契约测试统一由 Bun 执行；测试配置阶段缺失 Bun 即失败，
# 避免守卫静默跳过造成假绿。
find_program(GDA_BUN_EXECUTABLE NAMES bun bun.exe)
if(NOT GDA_BUN_EXECUTABLE)
    message(FATAL_ERROR "[gda] 未找到 Bun。源码守卫与 CLI 契约测试均由 Bun 执行；请安装 Bun 并确保 bun 在 PATH。")
endif()

# 业务子集源码 (从仓库根引用; ops 实现文件经 make_tools() 被 register_all.cpp 引用, 链接必需)
# resource_registry.cpp 被 code_exec_ops.cpp / resource_ops.cpp 引用 (grep 确认)
file(GLOB_RECURSE GDA_TOOLS_OPS_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/src/tools/domains/*/*_ops.cpp"
    "${CMAKE_SOURCE_DIR}/src/tools/base/*_ops.cpp")

# 链接依赖 (grep 确认)：
#   variant_json.cpp      — ops 大量调用 VariantJson::serialize/deserialize
#   scene_dirty_tracker.cpp — editor/group/property/scene/tilemap ops 调用
#   readback_util.cpp     — property/resource ops 调用 util::check_readback
#   scene_verify.cpp      — editor_ops.cpp 的 save 收据与 verify_scene_saved 调用
#                           scene_verify::compare_tree_with_text/read_text_file
#                           (tools/*_ops.cpp 由上方 GLOB 自动纳入，
#                           含 script_patch_ops.cpp 与 scene_spec_ops.cpp；
#                           game_bridge_verify.cpp 为游戏侧运行时，
#                           仅被 game_bridge.cpp 引用，不进 单元与边界测试业务源)
#
# 源清单聚合：基础业务源在 cmake/sources/gda_unit_sources.cmake，
# 各并行分支的测试源在 cmake/sources/api_unit_*.cmake，
# 两者在此汇入 GDA_UNIT_BUSINESS_SOURCES。
include(${CMAKE_SOURCE_DIR}/cmake/sources/gda_unit_sources.cmake)
include(${CMAKE_SOURCE_DIR}/cmake/sources/api_unit_contract.cmake)
include(${CMAKE_SOURCE_DIR}/cmake/sources/api_unit_storage.cmake)
include(${CMAKE_SOURCE_DIR}/cmake/sources/api_unit_transport.cmake)
include(${CMAKE_SOURCE_DIR}/cmake/sources/api_unit_instance_guard.cmake)

set(GDA_UNIT_BUSINESS_SOURCES
    ${GDA_UNIT_BUSINESS_SOURCES}
    ${GDA_UNIT_CONTRACT_SOURCES}
    ${GDA_UNIT_STORAGE_SOURCES}
    ${GDA_UNIT_TRANSPORT_SOURCES}
    ${GDA_UNIT_INSTANCE_GUARD_SOURCES})

# ====================================================================
# gda_unit_tests — 单元测试层 (不启动引擎, 不触碰 Godot API)
# ====================================================================
file(GLOB_RECURSE GDA_UNIT_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/unit/*.cpp")
list(FILTER GDA_UNIT_SOURCES EXCLUDE REGEX "/unit/gcp_envelope_test.cpp")

if(GDA_UNIT_SOURCES)
    set(GDA_UNIT_ALL_SOURCES ${GDA_UNIT_SOURCES} ${GDA_UNIT_BUSINESS_SOURCES})
    list(REMOVE_DUPLICATES GDA_UNIT_ALL_SOURCES)
    # 边界层用例经 api_unit_*.cmake 登记在业务源里，须从单元目标剔除避免重复注册
    list(FILTER GDA_UNIT_ALL_SOURCES EXCLUDE REGEX "/tests/boundary/")
    add_executable(gda_unit_tests ${GDA_UNIT_ALL_SOURCES})

    # skill 内容头 skill_content_embedded.h 由 cmake/skill_gen.cmake 构建期生成
    add_dependencies(gda_unit_tests gda_skill_embed_header)

    target_include_directories(gda_unit_tests PRIVATE
        ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/tests ${CMAKE_BINARY_DIR}/generated)
    target_link_libraries(gda_unit_tests PRIVATE
        godot-cpp GTest::gtest_main)
    if(WIN32)
        target_link_libraries(gda_unit_tests PRIVATE ws2_32)
    endif()
    if(MSVC)
        target_link_options(gda_unit_tests PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:godot-cpp>")
    endif()

    set_target_properties(gda_unit_tests PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        LINK_SEARCH_START_STATIC ON
        LINK_SEARCH_END_STATIC ON)

    gda_apply_job_pools(gda_unit_tests)

    gtest_discover_tests(gda_unit_tests PROPERTIES LABELS "unit")
endif()

# ====================================================================
# gda_boundary_tests — 边界测试层 (参数校验 / 拒绝路径 / 预算与超时 / 错误映射)
# 源清单走 glob, 新增 boundary/*_test.cpp 后重新 configure 即注册。
# 与单元层共用业务源, 仅排除 tests/ 下的用例文件避免重复注册。
# ====================================================================
file(GLOB GDA_BOUNDARY_TEST_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/boundary/*_test.cpp")

if(GDA_BOUNDARY_TEST_SOURCES)
    set(GDA_BOUNDARY_BUSINESS_SOURCES ${GDA_UNIT_BUSINESS_SOURCES})
    list(FILTER GDA_BOUNDARY_BUSINESS_SOURCES EXCLUDE REGEX "/tests/(unit|boundary)/")
    add_executable(gda_boundary_tests
        ${GDA_BOUNDARY_TEST_SOURCES}
        ${GDA_BOUNDARY_BUSINESS_SOURCES})

    add_dependencies(gda_boundary_tests gda_skill_embed_header)

    target_include_directories(gda_boundary_tests PRIVATE
        ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/tests ${CMAKE_BINARY_DIR}/generated)
    target_link_libraries(gda_boundary_tests PRIVATE
        godot-cpp GTest::gtest_main)
    if(WIN32)
        target_link_libraries(gda_boundary_tests PRIVATE ws2_32)
    endif()
    if(MSVC)
        target_link_options(gda_boundary_tests PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:godot-cpp>")
    endif()

    set_target_properties(gda_boundary_tests PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        LINK_SEARCH_START_STATIC ON
        LINK_SEARCH_END_STATIC ON)

    gda_apply_job_pools(gda_boundary_tests)

    gtest_discover_tests(gda_boundary_tests PROPERTIES LABELS "boundary")
endif()

# ====================================================================
# gda_integration_tests — 集成测试层 (进程内, 零引擎零项目绑定)
# 源清单走 glob, 新增 integration/*_test.cpp 后重新 configure 即注册。
# ====================================================================
file(GLOB GDA_INTEGRATION_TEST_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/*_test.cpp")
list(FILTER GDA_INTEGRATION_TEST_SOURCES EXCLUDE REGEX "/integration/gcp_contract_test.cpp")

if(GDA_INTEGRATION_TEST_SOURCES)
    set(GDA_INTEGRATION_BUSINESS_SOURCES ${GDA_UNIT_BUSINESS_SOURCES})
    list(FILTER GDA_INTEGRATION_BUSINESS_SOURCES EXCLUDE REGEX "/tests/(unit|boundary)/")
    add_executable(gda_integration_tests
        ${GDA_INTEGRATION_TEST_SOURCES}
        ${GDA_INTEGRATION_BUSINESS_SOURCES})

    add_dependencies(gda_integration_tests gda_skill_embed_header)

    target_include_directories(gda_integration_tests PRIVATE
        ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/tests ${CMAKE_BINARY_DIR}/generated)
    target_link_libraries(gda_integration_tests PRIVATE
        godot-cpp GTest::gtest_main)
    if(WIN32)
        target_link_libraries(gda_integration_tests PRIVATE ws2_32)
    endif()
    if(MSVC)
        target_link_options(gda_integration_tests PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:godot-cpp>")
    endif()

    set_target_properties(gda_integration_tests PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        LINK_SEARCH_START_STATIC ON
        LINK_SEARCH_END_STATIC ON)

    gda_apply_job_pools(gda_integration_tests)

    gtest_discover_tests(gda_integration_tests PROPERTIES LABELS "integration")
endif()

# ====================================================================
# gda_gcp_contract_tests — GCP 原生协议契约层 (纯 C++ 骨架, 独立链接)
# ====================================================================
file(GLOB GDA_GCP_CONTRACT_TEST_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/unit/gcp_envelope_test.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/integration/gcp_contract_test.cpp")

if(GDA_GCP_CONTRACT_TEST_SOURCES)
    add_executable(gda_gcp_contract_tests
        ${GDA_GCP_CONTRACT_TEST_SOURCES}
        ${GDA_GCP_CONTRACT_SOURCES})
    target_include_directories(gda_gcp_contract_tests PRIVATE
        ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/tests)
    target_link_libraries(gda_gcp_contract_tests PRIVATE GTest::gtest_main)
    set_target_properties(gda_gcp_contract_tests PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON)
    gtest_discover_tests(gda_gcp_contract_tests PROPERTIES LABELS "gcp_contract")
endif()

# ====================================================================
# gda_contract_server — 无 Godot 依赖的契约服务器 (GCP 核心 + IPC 传输)
# ====================================================================
set(GDA_CONTRACT_SERVER_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/contract/server.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/contract/control_shim.cpp
    ${CMAKE_SOURCE_DIR}/src/core/transport/ipc_transport.cpp
    ${CMAKE_SOURCE_DIR}/src/core/transport/ipc_framing.cpp
    ${CMAKE_SOURCE_DIR}/src/core/transport/api_token.cpp
    ${CMAKE_SOURCE_DIR}/src/core/observability/log_system.cpp
    ${CMAKE_SOURCE_DIR}/src/core/protocol/gcp_envelope.cpp
    ${CMAKE_SOURCE_DIR}/src/core/control/gcp_dispatcher.cpp
    ${CMAKE_SOURCE_DIR}/src/core/control/catalog_service.cpp
    ${CMAKE_SOURCE_DIR}/src/core/control/job_service.cpp
    ${CMAKE_SOURCE_DIR}/src/core/control/event_service.cpp
    ${CMAKE_SOURCE_DIR}/src/core/control/trace_service.cpp
    ${CMAKE_SOURCE_DIR}/src/util/json_value.cpp)

add_executable(gda_contract_server ${GDA_CONTRACT_SERVER_SOURCES})
target_include_directories(gda_contract_server PRIVATE
    ${CMAKE_SOURCE_DIR}/src ${CMAKE_BINARY_DIR}/generated)
if(WIN32)
    target_compile_definitions(gda_contract_server PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(gda_contract_server PRIVATE ws2_32)
endif()
target_link_libraries(gda_contract_server PRIVATE Threads::Threads)
set_target_properties(gda_contract_server PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON)


# ====================================================================
# gda_cli_tests — C++ CLI 库级单测（链接 gda_cli_core，零子进程）
# ====================================================================
include(${CMAKE_SOURCE_DIR}/cmake/sources/cli_unit_sources.cmake)

add_executable(gda_cli_process_helper ${CMAKE_CURRENT_SOURCE_DIR}/cli/process_helper.cpp)
set_target_properties(gda_cli_process_helper PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON)

add_executable(gda_cli_tests ${GDA_CLI_UNIT_TEST_SOURCES})
add_dependencies(gda_cli_tests gda_cli_process_helper)
target_include_directories(gda_cli_tests PRIVATE
    ${CMAKE_SOURCE_DIR}/src/cli
    ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(gda_cli_tests PRIVATE gda_cli_core GTest::gtest_main)
set_target_properties(gda_cli_tests PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON)
gda_apply_job_pools(gda_cli_tests)
gtest_discover_tests(gda_cli_tests PROPERTIES LABELS "cli_unit")

# ====================================================================
# gda_cli_contract_tests — C++ CLI 契约层（字节与形状断言）
# ====================================================================
add_executable(gda_cli_contract_tests ${GDA_CLI_CONTRACT_TEST_SOURCES})
target_include_directories(gda_cli_contract_tests PRIVATE
    ${CMAKE_SOURCE_DIR}/src/cli
    ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(gda_cli_contract_tests PRIVATE gda_cli_core GTest::gtest_main)
set_target_properties(gda_cli_contract_tests PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON)
gda_apply_job_pools(gda_cli_contract_tests)
gtest_discover_tests(gda_cli_contract_tests PROPERTIES LABELS "cli_contract")

# ── ctest 注册: 迁移守卫（零依赖，读源码断言，无需构建产物） ──
add_test(NAME migration_guard
    COMMAND ${CMAKE_COMMAND}
            -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/guard/migration_guard.cmake)

# ── ctest 注册: 注释守卫（零依赖，读源码断言，无需构建产物） ──
add_test(NAME comment_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/comment_guard.ts")

# ── ctest 注册: 无 Python 守卫（Bun 直跑；扫描 Python 文件与旧入口命令）──
add_test(NAME no_python_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/no_python_guard.ts"
            --root "${CMAKE_SOURCE_DIR}")
add_test(NAME no_python_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/no_python_guard.ts" --self-test)

# ── ctest 注册: 主线程契约守卫（零依赖，读源码断言 Godot API 直接调用）──
# 扫描 src/ 下的 *.cpp/*.hpp：外线程文件里的 Godot API 调用默认违规，
# 豁免表与线程上下文分类表以显式常量写在 guard/main_thread_guard.ts 内。
add_test(NAME main_thread_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/main_thread_guard.ts")

add_test(NAME layering_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/layering_guard.ts")
add_test(NAME layering_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/layering_guard.ts" --self-test)

# ── ctest 注册: 版本号一致性守卫（零依赖，读源码断言，全部版本钉与 VERSION 同值） ──
add_test(NAME version_sync_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/version_sync_guard.ts"
            --build-dir "${CMAKE_BINARY_DIR}")
add_test(NAME version_sync_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/version_sync_guard.ts" --self-test)

# ── ctest 注册: 测试源清单守卫（零依赖，读源码断言，无需构建产物） ──
# 解析根 add_library 直列源与 cmake/sources/ 生产清单，断言显式登记并集 == src/ 全部 .cpp，
# 测试源清单引用的 src/ 源 ⊆ 生产显式登记；ops glob 不补生产登记。
add_test(NAME source_manifest_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/source_manifest_guard.ts"
            --root "${CMAKE_SOURCE_DIR}")
add_test(NAME source_manifest_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/source_manifest_guard.ts" --self-test)

# ── ctest 注册: 已移除 MCP/旧协议禁用守卫（strict 已启用，禁止回退） ──
add_test(NAME no_mcp_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/no_mcp_guard.ts"
            --root "${CMAKE_SOURCE_DIR}" --strict)
add_test(NAME no_mcp_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/no_mcp_guard.ts" --self-test)
add_test(NAME no_mcp_json_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/no_mcp_json_guard.ts"
            --root "${CMAKE_SOURCE_DIR}" --strict)
add_test(NAME no_mcp_json_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/no_mcp_json_guard.ts" --self-test)

# ── ctest 注册: 工具域守卫（零依赖，读源码断言域规格与实现同名前缀） ──
# 断言 src/tools/<X>_tools.hpp 存在同前缀 <X>_ops.cpp / <X>_*_ops.cpp，
# 且规格文件引用的每个 <ns>::handle_* 都有定义；豁免与判据见 guard/tool_domain_guard.ts。
add_test(NAME tool_domain_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/tool_domain_guard.ts")

add_test(NAME tool_metadata_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/tool_metadata_guard.ts")

add_test(NAME install_docs_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/install_docs_guard.ts")
add_test(NAME install_docs_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/install_docs_guard.ts" --self-test)

add_test(NAME zip_layout_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/zip_layout_guard.ts")
add_test(NAME zip_layout_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/zip_layout_guard.ts" --self-test)

# ── ctest 注册: 知识库漂移守卫（现行 wiki 页与技能书的路径引用 + 数值核算总表）──
add_test(NAME wiki_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/wiki_guard.ts"
            --root "${CMAKE_SOURCE_DIR}")
add_test(NAME wiki_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/wiki_guard.ts" --self-test)

# ── ctest 注册: CLI 契约 mock conformance（Bun 驱动 gda.ts 与进程内 mock server）──
add_test(NAME platform_isolation_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/platform_isolation_guard.ts"
            --root "${CMAKE_SOURCE_DIR}")
add_test(NAME platform_isolation_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/platform_isolation_guard.ts" --self-test)
set_tests_properties(platform_isolation_guard platform_isolation_guard_self_test PROPERTIES LABELS "guard")

# ── ctest 注册: CLI 契约 mock conformance（Bun 驱动 gda.ts 与进程内 mock server）──
add_test(NAME cli_contract
    COMMAND "${GDA_BUN_EXECUTABLE}" test cli/tests/contract.test.ts)
set_tests_properties(cli_contract PROPERTIES
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    TIMEOUT 300)

# ── ctest 注册: 契约夹具与端到端（无 Godot 依赖）──
add_test(NAME contract_fixture_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/contract_fixture_guard.ts"
            --root "${CMAKE_SOURCE_DIR}")
add_test(NAME contract_fixture_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/contract_fixture_guard.ts" --self-test)
# ── ctest 注册: 跨语言契约守卫（C++ 错误码表 / CLI 退出码 / fixture 数字映射与协议版本）──
add_test(NAME cross_language_contract_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/cross_language_contract_guard.ts"
            --root "${CMAKE_SOURCE_DIR}" --exe "$<TARGET_FILE:gda_cli>")
add_test(NAME cross_language_contract_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/cross_language_contract_guard.ts" --self-test)
set_tests_properties(cross_language_contract_guard cross_language_contract_guard_self_test PROPERTIES
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    TIMEOUT 60
    LABELS "guard")
add_test(NAME cli_contract_e2e
    COMMAND "${GDA_BUN_EXECUTABLE}" test cli/tests/contract-e2e.test.ts)
set_tests_properties(contract_fixture_guard contract_fixture_guard_self_test cli_contract_e2e PROPERTIES
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    TIMEOUT 180
    LABELS "gcp_contract")
# ── ctest 注册: skills 契约守卫（Bun 直跑；失败输出文件:行号）──
# 校验技能书旧关键词、gda 命令/参数与 status 字段契约；
# 与 cli_unit 里的 skills_contract.test.ts 共享同一实现。
add_test(NAME skills_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/skills_guard.ts"
            --root "${CMAKE_SOURCE_DIR}" --exe "$<TARGET_FILE:gda_cli>")
add_test(NAME skills_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/skills_guard.ts"
            --root "${CMAKE_SOURCE_DIR}" --self-test --exe "$<TARGET_FILE:gda_cli>")
set_tests_properties(skills_guard skills_guard_self_test PROPERTIES LABELS "guard")

# ── ctest 注册: 新 CLI TS 单测（bun test cli/tests，cwd 为仓库根）──
# bun 在 configure 期即校验为必需（见上方 FATAL_ERROR）。
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/cli-test-tmp")
add_test(NAME cli_unit
    COMMAND ${CMAKE_COMMAND} -E env
            "GDA_TEST_TMPDIR=${CMAKE_BINARY_DIR}/cli-test-tmp"
            "TMP=${CMAKE_BINARY_DIR}/cli-test-tmp"
            "TEMP=${CMAKE_BINARY_DIR}/cli-test-tmp"
            "TMPDIR=${CMAKE_BINARY_DIR}/cli-test-tmp"
            "${GDA_BUN_EXECUTABLE}" test --timeout 20000 cli/tests)
set_tests_properties(cli_unit PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(cli_unit PROPERTIES TIMEOUT 900)

# --- ctest: guard self-tests (built-in negative samples, --self-test mode) ---
add_test(NAME migration_guard_self_test
    COMMAND ${CMAKE_COMMAND}
            -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
            -DSELF_TEST=ON
            -P ${CMAKE_CURRENT_SOURCE_DIR}/guard/migration_guard.cmake)
set_tests_properties(migration_guard_self_test PROPERTIES
    RESOURCE_LOCK migration_guard_self_test)

add_test(NAME comment_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/comment_guard.ts" --self-test)

add_test(NAME main_thread_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/main_thread_guard.ts" --self-test)

add_test(NAME tool_domain_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/tool_domain_guard.ts" --self-test)

add_test(NAME tool_metadata_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/tool_metadata_guard.ts" --self-test)

add_test(NAME test_inventory_guard
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/test_inventory_guard.ts")
add_test(NAME test_inventory_guard_self_test
    COMMAND "${GDA_BUN_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/guard/test_inventory_guard.ts" --self-test)
set_tests_properties(test_inventory_guard test_inventory_guard_self_test PROPERTIES
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
    LABELS "guard")

# ====================================================================
# ctest 层级标签：unit / boundary / integration 由 gtest_discover_tests 的
# PROPERTIES LABELS 标注；此处补齐源码守卫（guard）与 CLI 脚本项（cli）。
# 全量默认门仍是裸 ctest；分层执行用 ctest -L <label>。
# ====================================================================
set_tests_properties(
    migration_guard
    comment_guard
    no_python_guard
    main_thread_guard
    version_sync_guard
    version_sync_guard_self_test
    source_manifest_guard
    source_manifest_guard_self_test
    no_mcp_guard
    no_mcp_guard_self_test
    no_mcp_json_guard
    no_mcp_json_guard_self_test
    tool_domain_guard
    tool_metadata_guard
    install_docs_guard
    install_docs_guard_self_test
    tool_metadata_guard_self_test
    zip_layout_guard
    zip_layout_guard_self_test
    wiki_guard
    wiki_guard_self_test
    migration_guard_self_test
    comment_guard_self_test
    no_python_guard_self_test
    main_thread_guard_self_test
    layering_guard
    layering_guard_self_test
    tool_domain_guard_self_test
    PROPERTIES LABELS "guard")

set_tests_properties(cli_contract cli_unit PROPERTIES LABELS "cli")
# engine 层在盘点中显式可见：设置 GDA_GODOT_BIN 时注册真实 smoke；
# 未提供时保留一条禁用条目；steps 由 tests/engine/smoke.ts 动态注册，需手动执行。
if(DEFINED ENV{GDA_GODOT_BIN})
    add_test(NAME engine_smoke
        COMMAND ${GDA_BUN_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/engine/smoke.ts
            --godot $ENV{GDA_GODOT_BIN}
            --cli ${GDA_BUN_EXECUTABLE}
            --cli-runner ${CMAKE_SOURCE_DIR}/cli/bin/gda.ts
            --project ${CMAKE_SOURCE_DIR}/tests/engine/project
            --mode headless
            --report ${CMAKE_BINARY_DIR}/engine-report.json)
    set_tests_properties(engine_smoke PROPERTIES LABELS "engine;integration" TIMEOUT 900)
else()
    add_test(NAME engine_smoke_manual
        COMMAND ${CMAKE_COMMAND} -E echo "[engine] skipped: set GDA_GODOT_BIN to run the real Godot smoke (manual steps registered by tests/engine/smoke.ts)")
    set_tests_properties(engine_smoke_manual PROPERTIES LABELS "engine;integration" DISABLED TRUE)
endif()
