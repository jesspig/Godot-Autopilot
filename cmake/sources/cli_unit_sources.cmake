set(GDA_CLI_UNIT_BUSINESS_SOURCES
    ${CMAKE_SOURCE_DIR}/src/cli/model/json_text.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/model/version_output.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/spec/command_spec.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/stdio_windows.cpp
    ${CMAKE_SOURCE_DIR}/src/cli/platform/stdio_posix.cpp)

set(GDA_CLI_ENTRY_SOURCES
    ${CMAKE_SOURCE_DIR}/src/cli/main.cpp)

set(GDA_CLI_UNIT_TEST_SOURCES
    ${CMAKE_SOURCE_DIR}/tests/cli/command_spec_test.cpp)

set(GDA_CLI_CONTRACT_TEST_SOURCES
    ${CMAKE_SOURCE_DIR}/tests/cli/contract/version_contract_test.cpp)
