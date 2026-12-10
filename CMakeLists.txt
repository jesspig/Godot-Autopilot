cmake_minimum_required(VERSION 3.28...4.2)

# ── 编译器自动探测 (project 之前) ──
# 优先级: Clang/clang-cl > 系统默认
if(NOT DEFINED CACHE{CMAKE_CXX_COMPILER})
    if(WIN32)
        find_program(GDA_CLANG_CL NAMES clang-cl)
        if(GDA_CLANG_CL)
            set(CMAKE_C_COMPILER "${GDA_CLANG_CL}")
            set(CMAKE_CXX_COMPILER "${GDA_CLANG_CL}")
            set(CMAKE_C_FLAGS "--target=x86_64-pc-windows-msvc" CACHE STRING "")
            set(CMAKE_CXX_FLAGS "--target=x86_64-pc-windows-msvc" CACHE STRING "")
            message(STATUS "[gda] Auto-detected: clang-cl (${GDA_CLANG_CL})")
        endif()
    else()
        find_program(GDA_CLANGXX NAMES clang++-19 clang++-18 clang++-17 clang++-16 clang++)
        if(GDA_CLANGXX)
            set(CMAKE_CXX_COMPILER "${GDA_CLANGXX}")
            get_filename_component(_cxx_name "${GDA_CLANGXX}" NAME)
            if(_cxx_name MATCHES "^clang\\+\\+-(.+)$")
                set(_ver "${CMAKE_MATCH_1}")
                find_program(GDA_CLANG NAMES "clang-${_ver}" "clang")
            else()
                find_program(GDA_CLANG NAMES "clang")
            endif()
            if(GDA_CLANG)
                set(CMAKE_C_COMPILER "${GDA_CLANG}")
            endif()
        endif()
    endif()
endif()

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" GDA_VERSION)
string(STRIP "${GDA_VERSION}" GDA_VERSION)
string(REGEX MATCH "^[0-9]+\\.[0-9]+\\.[0-9]+" GDA_VERSION_NUMERIC "${GDA_VERSION}")
if(GDA_VERSION_NUMERIC STREQUAL "")
    message(FATAL_ERROR "[gda] VERSION must start with major.minor.patch: ${GDA_VERSION}")
endif()

project(Godot-Autopilot VERSION ${GDA_VERSION_NUMERIC} LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC OFF)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ── 模块包含 ──
list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# ── Ninja 探测 ──
find_program(GDA_NINJA NAMES ninja)
if(GDA_NINJA AND CMAKE_GENERATOR MATCHES "Ninja")
    message(STATUS "[gda] Ninja: ${GDA_NINJA}")
elseif(GDA_NINJA AND NOT CMAKE_GENERATOR MATCHES "Ninja")
    message(WARNING "[gda] Ninja available (${GDA_NINJA}) but generator is '${CMAKE_GENERATOR}'. Use -G Ninja for faster builds.")
endif()

option(GDA_BUILD_PLUGIN "Build the GDExtension plugin (CLI-only jobs turn this off)" ON)

include(Platform)
include(BuildOptimization)
include(CompilerOptions)
include(Cache)
include(Dependencies)
include(Lto)
include(skill_gen)

# ====================================================================
# godot-autopilot — SHARED (GDExtension)
# ====================================================================
configure_file(src/core/version.hpp.in "${CMAKE_BINARY_DIR}/generated/version.hpp" @ONLY)

if(GDA_BUILD_PLUGIN)

include(cmake/sources/gda_core.cmake)
include(cmake/sources/api_contract.cmake)
include(cmake/sources/api_storage.cmake)
include(cmake/sources/api_transport.cmake)
include(cmake/sources/api_instance_guard.cmake)

add_library(godot-autopilot SHARED
    ${GDA_CORE_SOURCES}
    ${GDA_API_CONTRACT_SOURCES}
    ${GDA_API_STORAGE_SOURCES}
    ${GDA_API_TRANSPORT_SOURCES}
    ${GDA_API_INSTANCE_GUARD_SOURCES}
    src/tools/domains/image/image_ops.cpp
    src/tools/domains/mesh/mesh_ops.cpp)

add_dependencies(godot-autopilot gda_skill_embed_header)

set_target_properties(godot-autopilot PROPERTIES
    UNITY_BUILD ${GDA_UNITY_ENABLED}
    UNITY_BUILD_BATCH_SIZE ${GDA_UNITY_BATCH})

gda_apply_job_pools(godot-autopilot)

target_include_directories(godot-autopilot PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}/generated)

target_link_libraries(godot-autopilot PRIVATE godot-cpp)
if(WIN32)
    target_link_libraries(godot-autopilot PRIVATE ws2_32)
endif()
if(MSVC)
    target_link_options(godot-autopilot PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:godot-cpp>")
endif()

endif()

# ====================================================================
# gda CLI (C++ 重写) — 三目标: gda_protocol / gda_cli_core / gda_cli
# 双轨期产物名 gda-cpp，切换阶段才改名为 gda。
# ====================================================================
include(cmake/sources/cli_foundation.cmake)

add_library(gda_protocol STATIC ${GDA_PROTOCOL_SOURCES})
target_include_directories(gda_protocol PUBLIC
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}/generated)
set_target_properties(gda_protocol PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON)

if(WIN32)
    set(GDA_CLI_PLATFORM_TARGET_SOURCES
        ${CMAKE_SOURCE_DIR}/src/cli/platform/stdio_windows.cpp
        ${CMAKE_SOURCE_DIR}/src/cli/platform/platform_win32.cpp
        ${CMAKE_SOURCE_DIR}/src/cli/platform/net_win32.cpp
        ${CMAKE_SOURCE_DIR}/src/cli/platform/process_win32.cpp)
else()
    set(GDA_CLI_PLATFORM_TARGET_SOURCES
        ${CMAKE_SOURCE_DIR}/src/cli/platform/stdio_posix.cpp
        ${CMAKE_SOURCE_DIR}/src/cli/platform/platform_posix.cpp
        ${CMAKE_SOURCE_DIR}/src/cli/platform/net_posix.cpp
        ${CMAKE_SOURCE_DIR}/src/cli/platform/process_posix.cpp)
endif()
list(APPEND GDA_CLI_PLATFORM_TARGET_SOURCES
    ${CMAKE_SOURCE_DIR}/src/cli/platform/random.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/lock.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/process_common.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/time.cpp)

add_library(gda_cli_core STATIC ${GDA_CLI_FOUNDATION_SOURCES} ${GDA_CLI_PLATFORM_TARGET_SOURCES})
target_include_directories(gda_cli_core PUBLIC
    ${CMAKE_SOURCE_DIR}/src/cli
    ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(gda_cli_core PUBLIC gda_protocol)
if(WIN32)
    target_link_libraries(gda_cli_core PUBLIC shell32 ws2_32 bcrypt)
endif()
set_target_properties(gda_cli_core PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON)
gda_apply_job_pools(gda_cli_core)

add_executable(gda_cli ${GDA_CLI_MAIN_SOURCES})
target_include_directories(gda_cli PRIVATE
    ${CMAKE_SOURCE_DIR}/src/cli
    ${CMAKE_BINARY_DIR}/generated)
target_link_libraries(gda_cli PRIVATE gda_cli_core)
set_target_properties(gda_cli PROPERTIES
    OUTPUT_NAME "gda-cpp"
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON)
gda_apply_job_pools(gda_cli)

# ====================================================================
# 测试基础设施 (默认关闭, 显式 -DGDA_ENABLE_TESTS=ON 启用)
# ====================================================================
option(GDA_ENABLE_TESTS "Enable tests" OFF)
if(GDA_ENABLE_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

