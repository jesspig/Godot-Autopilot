set(GDA_PROTOCOL_SOURCES
    src/core/protocol/gcp_envelope.cpp
    src/core/transport/ipc_framing.cpp
    src/core/transport/api_token.cpp
    src/util/json_value.cpp)

set(GDA_CLI_PLATFORM_SOURCES
    src/cli/platform/stdio_windows.cpp
    src/cli/platform/stdio_posix.cpp
    src/cli/platform/platform_win32.cpp
    src/cli/platform/platform_posix.cpp
    src/cli/platform/net_win32.cpp
    src/cli/platform/net_posix.cpp
    src/cli/platform/lock.cpp
    src/cli/platform/process_common.cpp
    src/cli/platform/process_posix.cpp
    src/cli/platform/process_win32.cpp
    src/cli/platform/time.cpp)

set(GDA_CLI_FOUNDATION_SOURCES
    src/cli/model/json_text.cpp
    src/cli/model/json_value.cpp
    src/cli/model/json_parse.cpp
    src/cli/model/exit_codes.cpp
    src/cli/model/envelope.cpp
    src/cli/model/payload.cpp
    src/cli/model/version_output.cpp
    src/cli/spec/command_spec.cpp
    src/cli/spec/command_tokens.cpp
    src/cli/spec/global_flags.cpp
    src/cli/spec/help.cpp
    src/cli/spec/parse_options.cpp
    src/cli/services/session/session.cpp
    src/cli/services/session/socket_channel.cpp)

set(GDA_CLI_MAIN_SOURCES
    src/cli/main.cpp)
