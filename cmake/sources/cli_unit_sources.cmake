set(GDA_CLI_UNIT_BUSINESS_SOURCES
    ${CMAKE_SOURCE_DIR}/src/cli/model/json_text.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/model/json_value.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/model/json_parse.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/model/exit_codes.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/model/envelope.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/model/payload.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/model/version_output.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/spec/command_spec.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/stdio_windows.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/stdio_posix.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/platform_win32.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/platform_posix.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/net_win32.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/net_posix.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/lock.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/process_common.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/process_posix.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/process_win32.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/time.cpp)

set(GDA_CLI_ENTRY_SOURCES
    ${CMAKE_SOURCE_DIR}/src/cli/main.cpp)

set(GDA_CLI_UNIT_TEST_SOURCES
    ${CMAKE_SOURCE_DIR}/tests/cli/command_spec_test.cpp
    ${CMAKE_SOURCE_DIR}/tests/cli/json_model_test.cpp
    ${CMAKE_SOURCE_DIR}/tests/cli/output_layer_test.cpp
    ${CMAKE_SOURCE_DIR}/tests/cli/platform_test.cpp
    ${CMAKE_SOURCE_DIR}/tests/cli/net_test.cpp
    ${CMAKE_SOURCE_DIR}/tests/cli/process_test.cpp
    ${CMAKE_SOURCE_DIR}/tests/cli/lock_test.cpp)

set(GDA_CLI_CONTRACT_TEST_SOURCES
    ${CMAKE_SOURCE_DIR}/tests/cli/contract/version_contract_test.cpp
    ${CMAKE_SOURCE_DIR}/tests/cli/contract/envelope_contract_test.cpp)
