#ifndef GODOT_AUTOPILOT_TOOLS_CSHARP_PROJECT_SETUP_HPP
#define GODOT_AUTOPILOT_TOOLS_CSHARP_PROJECT_SETUP_HPP

#include "util/json_value.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/project_settings.hpp>

#include <cctype>
#include <string>

#include "util/error_util.hpp"

namespace godot_autopilot {
namespace csharp_setup {

inline std::string engine_version_short() {
  auto *engine = godot::Engine::get_singleton();
  if (engine == nullptr)
    return "";
  const godot::Dictionary info = engine->get_version_info();
  if (!info.has("string"))
    return "";
  const std::string full =
      util::to_std(godot::String(info["string"]));
  const size_t dash = full.find('-');
  return dash == std::string::npos ? full : full.substr(0, dash);
}

inline std::string project_name() {
  auto *settings = godot::ProjectSettings::get_singleton();
  if (settings == nullptr)
    return "Game";
  if (!settings->has_setting("application/config/name"))
    return "Game";
  const std::string name =
      util::to_std(godot::String(settings->get_setting("application/config/name")));
  return name.empty() ? "Game" : name;
}

inline std::string assembly_name() {
  std::string out;
  for (const char raw : project_name()) {
    const unsigned char c = static_cast<unsigned char>(raw);
    if (std::isalnum(c) != 0 || c == '_') {
      out.push_back(static_cast<char>(c));
      continue;
    }
    if (!out.empty() && out.back() != '_')
      out.push_back('_');
  }
  while (!out.empty() && out.back() == '_')
    out.pop_back();
  if (out.empty())
    return "Game";
  if (std::isdigit(static_cast<unsigned char>(out[0])) != 0)
    out = "Game_" + out;
  return out;
}

inline std::string target_framework(const std::string &dotnet_version) {
  const size_t dot = dotnet_version.find('.');
  const std::string major =
      dot == std::string::npos ? dotnet_version : dotnet_version.substr(0, dot);
  if (major.empty())
    return "";
  for (const char c : major) {
    if (std::isdigit(static_cast<unsigned char>(c)) == 0)
      return "";
  }
  return "net" + major + ".0";
}

inline std::string project_file_name() { return project_name() + ".csproj"; }

inline std::string project_template(const std::string &target_framework_value) {
  const std::string sdk = engine_version_short();
  const std::string assembly = assembly_name();
  std::string out = "<Project Sdk=\"Godot.NET.Sdk/" + sdk + "\">\n";
  out += "  <PropertyGroup>\n";
  out += "    <TargetFramework>" + target_framework_value +
         "</TargetFramework>\n";
  out += "    <EnableDynamicLoading>true</EnableDynamicLoading>\n";
  out += "    <AssemblyName>" + assembly + "</AssemblyName>\n";
  out += "    <RootNamespace>" + assembly + "</RootNamespace>\n";
  out += "  </PropertyGroup>\n";
  out += "</Project>\n";
  return out;
}

inline godot_autopilot::util::JsonValue missing_project_error(const std::string &dotnet_version) {
  const std::string assembly = assembly_name();
  const std::string tfm = target_framework(dotnet_version);
  godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
  const std::string project_file = "res://" + project_file_name();
  error["error"] = godot_autopilot::util::JsonValue(
      "the current project is not a C# project; no res:// root .csproj/.sln was found");
  error["hint"] = godot_autopilot::util::JsonValue(
      "use write_file to create " + project_file +
      ", and set [dotnet] project/assembly_name in project.godot to \"" +
      assembly + "\"; then retry dotnet_environment and run create_csharp_script"
      " and build_csharp_assembly.");
  godot_autopilot::util::JsonValue template_info(godot_autopilot::util::JsonValue::object_tag);
  template_info["path"] = godot_autopilot::util::JsonValue(project_file);
  template_info["content"] =
      godot_autopilot::util::JsonValue(project_template(tfm.empty() ? "net8.0" : tfm));
  template_info["target_framework"] =
      godot_autopilot::util::JsonValue(tfm.empty() ? "net8.0" : tfm);
  template_info["assembly_name"] = godot_autopilot::util::JsonValue(assembly);
  error["template"] = std::move(template_info);
  return error;
}

inline godot_autopilot::util::JsonValue missing_project_short_error() {
  godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
  error["error"] = godot_autopilot::util::JsonValue(
      "the current project is not a C# project; no res:// root .csproj/.sln was found");
  error["hint"] = godot_autopilot::util::JsonValue(
      "run dotnet_environment first: it returns a csproj template ready to write based on the installed .NET SDK "
      "(path/content/target_framework/assembly_name).");
  return error;
}

} // namespace csharp_setup
} // namespace godot_autopilot

#endif
