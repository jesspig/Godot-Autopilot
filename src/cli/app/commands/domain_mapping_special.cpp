#include <string_view>

#include "app/commands/domain_params.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using Source = DomainParam::Source;
using Value = DomainParam::Value;

const DomainParam kSceneSaveParams[] = {
    {Source::kFlag, 0, "--path", "path", Value::kText, nullptr},
};

const DomainParam kSceneSignalParams[] = {
    {Source::kFlag, 0, "--from", "source_path", Value::kText, nullptr},
    {Source::kFlag, 0, "--signal", "signal", Value::kText, nullptr},
    {Source::kFlag, 0, "--to", "target_path", Value::kText, nullptr},
    {Source::kFlag, 0, "--method", "method", Value::kText, nullptr},
    {Source::kFlag, 0, "--no-persist", "persist", Value::kBooleanFalse, nullptr},
};

const DomainParam kScriptExecParams[] = {
    {Source::kMergeArgs, 0, nullptr, nullptr, Value::kText, nullptr},
    {Source::kFlag, 0, "--source", "source_code", Value::kJson, nullptr},
};

const DomainParam kGameInputParams[] = {
    {Source::kMergeArgs, 0, nullptr, nullptr, Value::kText, nullptr},
    {Source::kFlag, 0, "--type", "type", Value::kText, nullptr},
    {Source::kFlag, 0, "--mode", "mode", Value::kText, nullptr},
    {Source::kSpreadFlag, 0, "--event", "event", Value::kText, nullptr},
    {Source::kFlag, 0, "--duration", "duration_ms", Value::kNumber, nullptr},
};

const DomainParam kResourceSetParams[] = {
    {Source::kFlag, 0, "--path", "path", Value::kText, nullptr},
    {Source::kFlag, 0, "--name", "name", Value::kText, nullptr},
    {Source::kFlag, 0, "--object-id", "object_id", Value::kText, nullptr},
    {Source::kMergeArgs, 0, nullptr, nullptr, Value::kText, nullptr},
    {Source::kFlag, 0, "--property", "property", Value::kText, nullptr},
    {Source::kFlag, 0, "--value", "value", Value::kJson, nullptr},
};

const DomainParam kResourceImportParams[] = {
    {Source::kMergeArgs, 0, nullptr, nullptr, Value::kText, nullptr},
    {Source::kAppendArray, 0, "--path", "paths", Value::kText, nullptr},
};

const DomainParam kMonitorReportParams[] = {
    {Source::kPositional, 0, nullptr, "session", Value::kText, nullptr},
    {Source::kFlag, 0, "--slow", "slow_ms", Value::kNumberDefault, "33.3"},
};

const DomainParam kTestListParams[] = {
    {Source::kConstant, 0, nullptr, "kind", Value::kJson, "\"tests\""},
};

const DomainMapping kSpecialMappings[] = {
    {"scene.save", "save_editor_scene", nullptr, nullptr, "save", "--path", "save_as", kSceneSaveParams, 1},
    {"scene.signal", "signal_connect", "signal_disconnect", "--disconnect", nullptr, nullptr, nullptr,
     kSceneSignalParams, 5},
    {"script.exec", "execute_script", nullptr, nullptr, nullptr, nullptr, nullptr, kScriptExecParams, 2},
    {"game.input", "game_input", nullptr, nullptr, "queue", nullptr, nullptr, kGameInputParams, 5},
    {"resource.set", "resource_property", nullptr, nullptr, "set", nullptr, nullptr, kResourceSetParams, 6},
    {"resource.import", "resource_import", nullptr, nullptr, "reimport", nullptr, nullptr,
     kResourceImportParams, 2},
    {"monitor.report", "game_monitor", nullptr, nullptr, "report", nullptr, nullptr, kMonitorReportParams, 2},
    {"test.list", "resource_query", nullptr, nullptr, "list", nullptr, nullptr, kTestListParams, 1},
};

}  // namespace

const DomainMapping* find_special_domain_mapping(std::string_view path) {
  for (const DomainMapping& mapping : kSpecialMappings) {
    if (path == mapping.path) return &mapping;
  }
  return nullptr;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
