#pragma once

#include "spec/editor_commands.hpp"
#include "spec/project_commands.hpp"
#include "spec/tool_commands.hpp"
#include "spec/docs_commands.hpp"
#include "spec/debug_commands.hpp"
#include "spec/logs_commands.hpp"
#include "spec/scene_commands.hpp"
#include "spec/script_commands.hpp"
#include "spec/resource_commands.hpp"
#include "spec/game_commands.hpp"
#include "spec/test_commands.hpp"
#include "spec/job_commands.hpp"
#include "spec/trace_commands.hpp"
#include "spec/monitor_commands.hpp"
#include "spec/cache_commands.hpp"
#include "spec/update_commands.hpp"
#include "spec/doctor_commands.hpp"
#include "spec/shell_commands.hpp"
#include "spec/skills_commands.hpp"
#include "spec/install_commands.hpp"

namespace gda {
namespace cli {
namespace spec {

inline constexpr CommandSpan kCommandSources[] = {
    CommandSpan{kEditorCommands, kEditorCommandCount},
    CommandSpan{kProjectCommands, kProjectCommandCount},
    CommandSpan{kToolCommands, kToolCommandCount},
    CommandSpan{kDocsCommands, kDocsCommandCount},
    CommandSpan{kDebugCommands, kDebugCommandCount},
    CommandSpan{kLogsCommands, kLogsCommandCount},
    CommandSpan{kSceneCommands, kSceneCommandCount},
    CommandSpan{kScriptCommands, kScriptCommandCount},
    CommandSpan{kResourceCommands, kResourceCommandCount},
    CommandSpan{kGameCommands, kGameCommandCount},
    CommandSpan{kTestCommands, kTestCommandCount},
    CommandSpan{kJobCommands, kJobCommandCount},
    CommandSpan{kTraceCommands, kTraceCommandCount},
    CommandSpan{kMonitorCommands, kMonitorCommandCount},
    CommandSpan{kCacheCommands, kCacheCommandCount},
    CommandSpan{kUpdateCommands, kUpdateCommandCount},
    CommandSpan{kDoctorCommands, kDoctorCommandCount},
    CommandSpan{kShellCommands, kShellCommandCount},
    CommandSpan{kSkillsCommands, kSkillsCommandCount},
    CommandSpan{kInstallCommands, kInstallCommandCount},
};

inline constexpr std::size_t kCommandSourceCount = 20;

inline constexpr const CommandSpec* const kManifestOrder[] = {
    &kCacheCommands[2],
    &kCacheCommands[1],
    &kCacheCommands[0],
    &kDebugCommands[8],
    &kDebugCommands[1],
    &kDebugCommands[9],
    &kDebugCommands[4],
    &kDebugCommands[2],
    &kDebugCommands[7],
    &kDebugCommands[6],
    &kDebugCommands[3],
    &kDebugCommands[0],
    &kDebugCommands[5],
    &kDocsCommands[3],
    &kDocsCommands[5],
    &kDocsCommands[4],
    &kDocsCommands[2],
    &kDocsCommands[1],
    &kDocsCommands[0],
    &kDoctorCommands[1],
    &kDoctorCommands[0],
    &kEditorCommands[1],
    &kEditorCommands[5],
    &kEditorCommands[4],
    &kEditorCommands[2],
    &kEditorCommands[0],
    &kEditorCommands[3],
    &kGameCommands[5],
    &kGameCommands[6],
    &kGameCommands[4],
    &kGameCommands[3],
    &kGameCommands[7],
    &kGameCommands[0],
    &kGameCommands[2],
    &kGameCommands[1],
    &kInstallCommands[1],
    &kInstallCommands[0],
    &kJobCommands[4],
    &kJobCommands[6],
    &kJobCommands[1],
    &kJobCommands[0],
    &kJobCommands[5],
    &kJobCommands[2],
    &kJobCommands[3],
    &kLogsCommands[5],
    &kLogsCommands[2],
    &kLogsCommands[3],
    &kLogsCommands[1],
    &kLogsCommands[4],
    &kLogsCommands[0],
    &kMonitorCommands[3],
    &kMonitorCommands[2],
    &kMonitorCommands[1],
    &kMonitorCommands[0],
    &kProjectCommands[1],
    &kProjectCommands[0],
    &kProjectCommands[2],
    &kResourceCommands[5],
    &kResourceCommands[8],
    &kResourceCommands[4],
    &kResourceCommands[0],
    &kResourceCommands[10],
    &kResourceCommands[2],
    &kResourceCommands[11],
    &kResourceCommands[9],
    &kResourceCommands[7],
    &kResourceCommands[6],
    &kResourceCommands[1],
    &kResourceCommands[3],
    &kSceneCommands[2],
    &kSceneCommands[9],
    &kSceneCommands[0],
    &kSceneCommands[5],
    &kSceneCommands[1],
    &kSceneCommands[6],
    &kSceneCommands[3],
    &kSceneCommands[7],
    &kSceneCommands[4],
    &kSceneCommands[8],
    &kScriptCommands[6],
    &kScriptCommands[5],
    &kScriptCommands[2],
    &kScriptCommands[3],
    &kScriptCommands[7],
    &kScriptCommands[0],
    &kScriptCommands[4],
    &kScriptCommands[1],
    &kScriptCommands[8],
    &kScriptCommands[9],
    &kShellCommands[0],
    &kSkillsCommands[0],
    &kSkillsCommands[1],
    &kTestCommands[0],
    &kTestCommands[1],
    &kTestCommands[3],
    &kTestCommands[2],
    &kTestCommands[5],
    &kTestCommands[4],
    &kToolCommands[5],
    &kToolCommands[2],
    &kToolCommands[4],
    &kToolCommands[1],
    &kToolCommands[0],
    &kToolCommands[3],
    &kTraceCommands[5],
    &kTraceCommands[4],
    &kTraceCommands[0],
    &kTraceCommands[1],
    &kTraceCommands[3],
    &kTraceCommands[2],
    &kUpdateCommands[0],
    &kUpdateCommands[1],
};

inline constexpr std::size_t kManifestOrderCount = 112;

inline constexpr GroupSpec kGroups[] = {
    GroupSpec{"editor", "Editor and instance lifecycle"},
    GroupSpec{"project", "Project discovery and metadata"},
    GroupSpec{"tool", "Tool discovery and generic tool calls"},
    GroupSpec{"docs", "Engine documentation cache and lookup"},
    GroupSpec{"debug", "Live editor inspection and evaluation"},
    GroupSpec{"logs", "Instance logs and log streams"},
    GroupSpec{"scene", "Scene opening, editing, and saving"},
    GroupSpec{"script", "Script reading and editing"},
    GroupSpec{"resource", "Project resources, templates, and prompts"},
    GroupSpec{"game", "Game run lifecycle"},
    GroupSpec{"test", "Test suites and runs"},
    GroupSpec{"job", "Asynchronous jobs"},
    GroupSpec{"trace", "Trace events and latency reports"},
    GroupSpec{"monitor", "Game monitor sessions and reports"},
    GroupSpec{"cache", "Local cache manifests and entries"},
    GroupSpec{"update", "CLI, skills, and plugin updates"},
    GroupSpec{"doctor", "Environment diagnostics"},
    GroupSpec{"shell", "Shell-level execution"},
    GroupSpec{"skills", "Bundled skill books"},
    GroupSpec{"install", "Install skills and the Godot plugin"},
};

inline constexpr std::size_t kGroupCount = 20;

inline constexpr AliasSpec kAliases[] = {
    AliasSpec{"cache", "cache.list"},
    AliasSpec{"call", "tool.call"},
    AliasSpec{"categories", "tool.categories"},
    AliasSpec{"describe", "tool.describe"},
    AliasSpec{"diagnose", "doctor.diagnose"},
    AliasSpec{"docs", "docs.status"},
    AliasSpec{"install", "install.skills"},
    AliasSpec{"install plugin", "install.plugin"},
    AliasSpec{"install skills", "install.skills"},
    AliasSpec{"list", "editor.list"},
    AliasSpec{"logs", "logs.show"},
    AliasSpec{"monitor", "monitor.status"},
    AliasSpec{"ping", "editor.ping"},
    AliasSpec{"projects", "project.list"},
    AliasSpec{"restart", "editor.restart"},
    AliasSpec{"search", "tool.search"},
    AliasSpec{"skills", "skills.list"},
    AliasSpec{"skills list", "skills.list"},
    AliasSpec{"skills show", "skills.show"},
    AliasSpec{"start", "editor.start"},
    AliasSpec{"status", "editor.status"},
    AliasSpec{"stop", "editor.stop"},
    AliasSpec{"tools", "tool.list"},
    AliasSpec{"trace", "trace.list"},
    AliasSpec{"update", "update.run"},
};

inline constexpr std::size_t kAliasCount = 25;

inline constexpr FlagMigrationSpec kFlagMigrations[] = {
    FlagMigrationSpec{"--direct", "gda tool call", "one generic call surface"},
    FlagMigrationSpec{"--input", "--confirm", "business confirmation replaces interactive input responses"},
    FlagMigrationSpec{"--async", "gda job", "jobs are a first-class command group"},
    FlagMigrationSpec{"--json", "--format json", "one output format flag with a compatibility alias"},
    FlagMigrationSpec{"--force", "--force-stop / --force-clear / --force-install", "one meaning per command"},
    FlagMigrationSpec{"--all", "--all-projects / --all-buckets", "one meaning per command"},
    FlagMigrationSpec{"--file", "--report-file / --skill-file / --input-file", "one meaning per command"},
    FlagMigrationSpec{"--probe", "--probe-level / --probe-port", "one meaning per command"},
    FlagMigrationSpec{"--format (trace export)", "--export-format", "output format and export format separated"},
    FlagMigrationSpec{"--legacy-output", "--format json", "one output format flag"},
    FlagMigrationSpec{"--protocol", "--socket", "native IPC endpoints replace text protocol"},
};

inline constexpr std::size_t kFlagMigrationCount = 11;

inline constexpr ExitCodeSpec kExitCodes[] = {
    ExitCodeSpec{0, "success"},
    ExitCodeSpec{1, "tool or business failure"},
    ExitCodeSpec{2, "transport or environment failure"},
    ExitCodeSpec{3, "usage error"},
    ExitCodeSpec{4, "confirmation required"},
    ExitCodeSpec{130, "interrupted"},
};

inline constexpr std::size_t kExitCodeCount = 6;

}  // namespace spec
}  // namespace cli
}  // namespace gda
