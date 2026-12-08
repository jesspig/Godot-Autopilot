#include "app/commands/doctor.hpp"

#include <string>
#include <vector>

#include "app/catalog.hpp"
#include "app/commands/helpers.hpp"
#include "app/native.hpp"
#include "app/output.hpp"
#include "model/json_value.hpp"
#include "platform/process.hpp"

namespace gda {
namespace cli {
namespace app {
namespace {

using gda::cli::model::JsonValue;

struct DoctorCheck {
  std::string id;
  std::string code;
  std::string status;
  std::string detail;
  std::string remediation;
};

JsonValue check_json(const DoctorCheck& check) {
  JsonValue value = JsonValue::object();
  value.set("id", JsonValue::string(check.id));
  value.set("code", JsonValue::string(check.code));
  value.set("status", JsonValue::string(check.status));
  value.set("detail", JsonValue::string(check.detail));
  value.set("remediation", JsonValue::string(check.remediation));
  return value;
}

std::string ci_detail(const std::string& text) {
  std::string out;
  std::size_t index = 0;
  while (index < text.size()) {
    const bool drive = index + 2 < text.size() &&
                       ((text[index] >= 'A' && text[index] <= 'Z') || (text[index] >= 'a' && text[index] <= 'z')) &&
                       text[index + 1] == ':' && (text[index + 2] == '\\' || text[index + 2] == '/');
    if (drive) {
      std::size_t end = index;
      while (end < text.size() && text[end] != ' ' && text[end] != ',' && text[end] != ';') ++end;
      out += "<path>";
      index = end;
      continue;
    }
    out.push_back(text[index]);
    ++index;
  }
  return out;
}

bool has_offline_catalog(const CommandContext& context) {
  return app::has_offline_catalog(context.cli_home);
}

JsonValue report_json(const std::string& mode, const std::vector<DoctorCheck>& checks, bool ok) {
  JsonValue payload = JsonValue::object();
  payload.set("schema_version", JsonValue::number(1));
  payload.set("ok", JsonValue::boolean(ok));
  payload.set("mode", JsonValue::string(mode));
  JsonValue array = JsonValue::array();
  int ok_count = 0;
  int warn_count = 0;
  int error_count = 0;
  for (const DoctorCheck& check : checks) {
    DoctorCheck entry = check;
    if (mode == "ci") entry.detail = ci_detail(entry.detail);
    if (entry.status == "ok") ++ok_count;
    if (entry.status == "warn") ++warn_count;
    if (entry.status == "error") ++error_count;
    array.push(check_json(entry));
  }
  payload.set("checks", std::move(array));
  JsonValue summary = JsonValue::object();
  summary.set("ok", JsonValue::number(ok_count));
  summary.set("warn", JsonValue::number(warn_count));
  summary.set("error", JsonValue::number(error_count));
  payload.set("summary", std::move(summary));
  return payload;
}

bool ci_mode(const CommandContext& context) { return context.options->boolean("--ci"); }

}  // namespace

int doctor_run(const CommandContext& context) {
  const std::string mode = ci_mode(context) ? "ci" : "full";
  std::vector<DoctorCheck> checks;
  DoctorCheck registry;
  registry.id = "registry";
  registry.code = "GDA_REGISTRY_OK";
  registry.status = "ok";
  registry.detail = "0 registered instance(s)";
  registry.remediation = "none";
  checks.push_back(registry);

  DoctorCheck instances;
  instances.id = "instances";
  instances.code = "GDA_NO_INSTANCE";
  instances.status = "warn";
  instances.detail = "no registered instance";
  instances.remediation =
      "Run 'gda editor start --project <dir>' or open the editor with the plugin enabled.";
  checks.push_back(instances);

  DoctorCheck native;
  native.id = "native";
  native.code = "GDA_IPC_ENDPOINT_MISSING";
  native.status = "warn";
  native.detail = "no live instance advertises a native IPC endpoint";
  native.remediation =
      "Restart the editor so the plugin binds its native IPC channel; the doctor only uses the native "
      "control plane.";
  checks.push_back(native);

  DoctorCheck catalog;
  catalog.id = "catalog";
  if (!has_offline_catalog(context)) {
    catalog.code = "GDA_CATALOG_MISSING";
    catalog.status = "warn";
    catalog.detail = "no offline catalog cached";
    catalog.remediation = "Run 'gda tool list' against a live instance to cache a hash-verified catalog.";
  } else {
    CatalogDocument document;
    std::string error;
    if (read_offline_catalog(context.cli_home, document, error)) {
      catalog.code = "GDA_CATALOG_OK";
      catalog.status = "ok";
      catalog.detail = std::to_string(document.tools.size()) + " tools, hash " + document.hash;
      catalog.remediation = "none";
    } else {
      catalog.code = "GDA_CATALOG_HASH_MISMATCH";
      catalog.status = "error";
      catalog.detail = error;
      catalog.remediation = "Remove the cached catalog and run 'gda tool list' again.";
    }
  }
  checks.push_back(catalog);

  bool ok = true;
  for (const DoctorCheck& check : checks) {
    if (check.status == "error") ok = false;
  }
  write_payload(context, report_json(mode, checks, ok), "doctor.run", true);
  return ok ? 0 : 2;
}

int doctor_diagnose(const CommandContext& context) {
  const std::string mode = ci_mode(context) ? "ci" : "full";
  std::vector<DoctorCheck> checks;
  bool ok = true;
  const target::TargetResult resolution = target::resolve_native_target(
      selector_from(*context.options), context.targets, context.cwd, context.plugin_root);
  if (!resolution.ok) {
    DoctorCheck check;
    check.id = "target";
    check.code = "GDA_TARGET_FAILED";
    check.status = "error";
    check.detail = resolution.failure.message;
    check.remediation = resolution.failure.suggestion.empty()
                            ? "Run 'gda editor list' and pass --id, --socket, or --project."
                            : resolution.failure.suggestion + " Pass --id to pin a specific instance.";
    checks.push_back(check);
    ok = false;
  } else {
    DoctorCheck target_check;
    target_check.id = "target";
    target_check.code = "GDA_TARGET_OK";
    target_check.status = "ok";
    target_check.detail = "resolved via " + resolution.target.chain;
    target_check.remediation = "none";
    checks.push_back(target_check);

    DoctorCheck identity;
    identity.id = "identity";
    identity.code = "GDA_INSTANCE_FRESH";
    identity.status = "ok";
    const std::int64_t pid = resolution.target.has_record ? resolution.target.record.pid
                                                          : (resolution.target.has_cli_instance
                                                                 ? resolution.target.instance.pid
                                                                 : 0);
    identity.detail = "pid " + std::to_string(pid);
    identity.remediation = "none";
    checks.push_back(identity);

    if (!resolution.target.has_endpoint) {
      DoctorCheck native;
      native.id = "native";
      native.code = "GDA_IPC_ENDPOINT_MISSING";
      native.status = "error";
      native.detail = "no native IPC endpoint";
      native.remediation = "Pass --socket or restart the editor with the plugin enabled.";
      checks.push_back(native);
      ok = false;
    } else {
      DoctorCheck native;
      native.id = "native";
      native.code = "GDA_IPC_ENDPOINT_OK";
      native.status = "ok";
      native.detail = resolution.target.endpoint.kind == services::session::EndpointKind::kTcp ? "tcp" : "unix";
      native.remediation = "none";
      checks.push_back(native);

      const NativeCall hello = native_call(resolution.target.endpoint, "hello", {},
                                           native_identity(resolution.target), auth_timeout_millis(*context.options));
      DoctorCheck hello_check;
      hello_check.id = "hello";
      if (hello.ok) {
        hello_check.code = "GDA_NATIVE_OK";
        hello_check.status = "ok";
        const JsonValue* instance_id = hello.result.find("instance_id");
        hello_check.detail = "instance " +
                             (instance_id != nullptr && instance_id->is_string() ? instance_id->as_string()
                                                                                 : std::string());
        hello_check.remediation = "none";
      } else {
        hello_check.code = "GDA_NATIVE_FAILED";
        hello_check.status = "error";
        hello_check.detail = hello.message;
        hello_check.remediation =
            "Check that the plugin's native dispatcher is enabled; there is no alternate control-plane "
            "channel.";
        ok = false;
      }
      checks.push_back(hello_check);
    }
  }
  write_payload(context, report_json(mode, checks, ok), "doctor.diagnose", true);
  return ok ? 0 : 2;
}

}  // namespace app
}  // namespace cli
}  // namespace gda
