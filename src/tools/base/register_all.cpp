#include "tools/base/register_all.hpp"
#include "tools/base/tool_surface.hpp"
#include "core/command_queue.hpp"
#include "core/export_guard.hpp"
#include "core/observability/log_system.hpp"
#include "core/observability/monitor.hpp"
#include "util/input_guards.hpp"
#include <version.hpp>
#include "tools/base/code_exec_ops.hpp"
#include "tools/base/dispatch.hpp"
#include "tools/base/domain_hooks.hpp"
#include "tools/base/dynamic_spec_store.hpp"
#include "tools/domains/capture/capture_ops.hpp"
#include "tools/domains/debugger/debugger_ops.hpp"
#include "tools/domains/editor/editor_ops.hpp"
#include "tools/domains/os/os_ops.hpp"
#include "tools/domains/group/group_tools.hpp"
#include "tools/domains/capture/capture_tools.hpp"
#include "tools/domains/spriteframes/spriteframes_tools.hpp"
#include "tools/domains/config/config_tools.hpp"
#include "tools/domains/csharp_bridge/csharp_bridge_tools.hpp"
#include "tools/domains/debug/debug_tools.hpp"
#include "tools/domains/audio/audio_tools.hpp"
#include "tools/domains/render/render_tools.hpp"
#include "tools/domains/display/display_tools.hpp"
#include "tools/domains/editor/editor_tools.hpp"
#include "tools/domains/input/input_tools.hpp"
#include "tools/domains/image/image_tools.hpp"
#include "tools/domains/mesh/mesh_tools.hpp"
#include "tools/domains/os/os_tools.hpp"
#include "tools/domains/physics/physics_tools.hpp"
#include "tools/domains/scene/scene_tools.hpp"
#include "tools/domains/scene_tree/scene_tree_tools.hpp"
#include "tools/domains/resource/resource_tools.hpp"
#include "tools/domains/script/script_tools.hpp"
#include "tools/domains/nav/nav_tools.hpp"
#include "tools/domains/text/text_tools.hpp"
#include "tools/domains/tilemap/tilemap_tools.hpp"
#include "tools/domains/tileset/tileset_tools.hpp"
#include "tools/domains/input_map/input_map_tools.hpp"
#include "tools/domains/debugger/debugger_tools.hpp"
#include "tools/domains/doc/doc_tools.hpp"
#include "tools/domains/game/game_tools.hpp"
#include "tools/domains/property/property_tools.hpp"
#include "tools/domains/log/log_tools.hpp"
#include "tools/domains/animation/animation_tools.hpp"
#include "tools/domains/theme/theme_tools.hpp"
#include "tools/domains/test/test_tools.hpp"
#include "tools/domains/analyze/analyze_tools.hpp"
#include "tools/domains/monitor/monitor_tools.hpp"
#include "tools/domains/gridmap/gridmap_tools.hpp"
#include "tools/domains/tween/tween_tools.hpp"
#include "tools/base/runtime_ops.hpp"
#include "tools/base/schema_builder.hpp"
#include "tools/base/tool_base.hpp"
#include "tools/base/tool_invoke.hpp"
#include "tools/base/tool_registry.hpp"
#include "tools/base/side_effect_policy.hpp"
#include "tools/base/tool_spec.hpp"
#include "util/json_value.hpp"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#ifdef GetObject
#undef GetObject
#endif


namespace godot_autopilot {

namespace {

class RegisteredDebuggerSessionBackend final
    : public godot_autopilot::domain_hooks::DebuggerSessionBackend {
public:
  std::vector<int32_t> session_ids() const override {
    auto *plugin = godot_autopilot::debugger_ops::DebugCapturePlugin::get_instance();
    return plugin != nullptr ? plugin->get_session_ids() : std::vector<int32_t>();
  }

  godot_autopilot::domain_hooks::DebuggerSessionHandle session(int32_t id) const override {
    godot_autopilot::domain_hooks::DebuggerSessionHandle handle;
    auto *plugin = godot_autopilot::debugger_ops::DebugCapturePlugin::get_instance();
    if (plugin == nullptr) return handle;
    const auto session_ref = plugin->get_session(id);
    handle.valid = session_ref.is_valid();
    if (!handle.valid) return handle;
    handle.id = id;
    handle.active = session_ref->is_active();
    handle.breaked = session_ref->is_breaked();
    handle.ready = plugin->is_session_ready(id);
    handle.scene_ready = plugin->is_session_scene_ready(id);
    handle.send = [id](const std::string &name, const std::string &payload) {
      auto *current = godot_autopilot::debugger_ops::DebugCapturePlugin::get_instance();
      if (current == nullptr) return;
      godot::Array data;
      data.push_back(godot::String::utf8(payload.c_str()));
      const auto target = current->get_session(id);
      if (target.is_valid()) target->send_message(godot::String::utf8(name.c_str()), data);
    };
    return handle;
  }

  bool session_ready(int32_t id) const override {
    auto *plugin = godot_autopilot::debugger_ops::DebugCapturePlugin::get_instance();
    return plugin != nullptr && plugin->is_session_ready(id);
  }

  bool session_scene_ready(int32_t id) const override {
    auto *plugin = godot_autopilot::debugger_ops::DebugCapturePlugin::get_instance();
    return plugin != nullptr && plugin->is_session_scene_ready(id);
  }

  void forget_ready_session(int32_t id) override {
    auto *plugin = godot_autopilot::debugger_ops::DebugCapturePlugin::get_instance();
    if (plugin != nullptr) plugin->forget_ready_session(id);
  }

  bool broadcast(const std::string &command,
                 const std::string &payload_json) const override {
    auto *plugin = godot_autopilot::debugger_ops::DebugCapturePlugin::get_instance();
    if (plugin == nullptr) return false;
    godot::Array data;
    const godot_autopilot::util::JsonValue payload =
        godot_autopilot::util::JsonValue::Parse(payload_json);
    if (payload.IsArray()) {
      for (const godot_autopilot::util::JsonValue &item : payload.GetArray()) {
        data.push_back(godot::String::utf8(item.Dump().c_str()));
      }
    }
    bool sent = false;
    for (const int32_t id : plugin->get_session_ids()) {
      const auto target = plugin->get_session(id);
      if (!target.is_valid() || !target->is_active()) {
        if (target.is_valid()) plugin->forget_ready_session(id);
        continue;
      }
      if (!plugin->is_session_ready(id)) continue;
      target->send_message(godot::String::utf8(command.c_str()), data);
      sent = true;
    }
    return sent;
  }

  bool reload_scripts(int32_t id, const std::string &paths_json) const override {
    auto *plugin = godot_autopilot::debugger_ops::DebugCapturePlugin::get_instance();
    if (plugin == nullptr) return false;
    const auto target = plugin->get_session(id);
    if (!target.is_valid() || !target->is_active() || !plugin->is_session_ready(id))
      return false;
    const godot_autopilot::util::JsonValue paths =
        godot_autopilot::util::JsonValue::Parse(paths_json);
    godot::Array data;
    if (paths.IsArray()) {
      for (const godot_autopilot::util::JsonValue &item : paths.GetArray()) {
        data.push_back(godot::String::utf8(item.GetString().c_str()));
      }
    }
    if (data.is_empty()) {
      target->send_message(godot::String("reload_all_scripts"), data);
    } else {
      target->send_message(godot::String("reload_scripts"), data);
    }
    return true;
  }
};

static void install_domain_hooks() {
  using godot_autopilot::domain_hooks::CaptureSaveRequest;
  using godot_autopilot::domain_hooks::SessionReadinessView;
  godot_autopilot::domain_hooks::register_deferred_wait(
      "os_process", [](const godot_autopilot::util::JsonValue &ctx, int64_t timeout) {
        const godot_autopilot::util::JsonValue *id = ctx.Find("id");
        return godot_autopilot::os_ops::wait_os_process(
            id != nullptr && id->IsInt() ? id->GetInt() : 0, timeout);
      });
  godot_autopilot::domain_hooks::register_deferred_wait(
      "editor_scene_switch",
      [](const godot_autopilot::util::JsonValue &ctx, int64_t timeout) {
        const godot_autopilot::util::JsonValue *id = ctx.Find("id");
        return godot_autopilot::editor_ops::wait_scene_switch(
            id != nullptr && id->IsInt() ? id->GetInt() : 0, timeout);
      });
  godot_autopilot::domain_hooks::register_deferred_wait(
      "csharp_build", [](const godot_autopilot::util::JsonValue &ctx, int64_t timeout) {
        return godot_autopilot::editor_ops::wait_csharp_build(ctx, timeout);
      });
  godot_autopilot::domain_hooks::set_observe_capture_hook([]() {
    return godot_autopilot::capture_ops::handle_capture_viewport(
        godot_autopilot::util::JsonValue::Parse(R"({"target":"editor"})"));
  });
  godot_autopilot::domain_hooks::set_debugger_session_backend(
      std::make_shared<RegisteredDebuggerSessionBackend>());
  godot_autopilot::domain_hooks::set_debugger_log_hooks(
      []() { return godot_autopilot::debugger_ops::capture_log_count(); },
      [](size_t before) {
        return godot_autopilot::debugger_ops::capture_new_error_text(before);
      },
      [](size_t before) {
        return godot_autopilot::debugger_ops::capture_new_output_text(before);
      });
  godot_autopilot::domain_hooks::set_capture_hooks(
      [](const uint8_t *data, size_t length) {
        return godot_autopilot::capture_ops::base64_encode(data, length);
      },
      [](const std::vector<uint8_t> &bytes, const CaptureSaveRequest &request) {
        godot::PackedByteArray packed;
        packed.resize(static_cast<int64_t>(bytes.size()));
        if (!bytes.empty()) {
          std::memcpy(packed.ptrw(), bytes.data(), bytes.size());
        }
        godot_autopilot::capture_ops::CaptureSaveOptions options;
        options.save = request.save;
        options.save_dir = request.save_dir;
        return godot_autopilot::capture_ops::save_capture_bytes(packed, options);
      });
  godot_autopilot::domain_hooks::set_session_readiness_hook([](int32_t id) {
    const godot_autopilot::debugger_ops::SessionReadiness state =
        godot_autopilot::debugger_ops::session_readiness(id);
    SessionReadinessView view;
    view.extension_responded = state.extension_responded;
    view.ready = state.ready;
    view.scene_ready = state.scene_ready;
    view.hello_attempts = state.hello_attempts;
    return view;
  });
}

} // namespace

static SurfacePtr g_surface = [] {
  auto surface = std::make_shared<ToolSurface>();
  surface->registry = std::make_shared<ToolRegistry>();
  return surface;
}();
static ToolCatalog *g_legacy_catalog_view = nullptr;
static Bm25Index *g_legacy_index_view = nullptr;
static int g_port = 0;

SurfacePtr acquire_tool_surface() {
  return std::atomic_load_explicit(&g_surface, std::memory_order_acquire);
}

void publish_tool_surface(SurfacePtr surface) {
  std::atomic_store_explicit(&g_surface, std::move(surface),
                             std::memory_order_release);
}

void clear_tool_surface() {
  auto surface = std::make_shared<ToolSurface>();
  surface->registry = std::make_shared<ToolRegistry>();
  publish_tool_surface(std::move(surface));
}

static void audit_destructive_declarations(const ToolRegistry &registry) {
  std::vector<side_effect_policy::ToolDeclaration> declarations;
  for (const auto &tool : registry.all_any()) {
    side_effect_policy::ToolDeclaration entry;
    entry.name = tool->meta().name;
    entry.description = tool->meta().description;
    entry.destructive = side_effect_of(*tool) == SideEffect::Destructive;
    declarations.push_back(std::move(entry));
  }
  const std::vector<std::string> suspects =
      side_effect_policy::destructive_suspects(declarations);
  if (suspects.empty()) {
    return;
  }
  std::string names;
  for (const std::string &name : suspects) {
    if (!names.empty())
      names += ", ";
    names += name;
  }
  LogSystem::instance().log(
      LogLevel::Warning, LogCategory::Tools,
      "tools with destruction-shaped names or descriptions are not declared "
      "destructive: " + names);
  monitor::lifecycle(
      "destructive_declaration_audit",
      monitor::build_attrs({{"suspects", std::to_string(suspects.size())}}));
}

static godot_autopilot::util::JsonValue meta_categories_impl(const SurfacePtr& surface) {
    auto cats = surface->catalog->get_categories();
    godot_autopilot::util::JsonValue j(godot_autopilot::util::JsonValue::object_tag);
    godot_autopilot::util::JsonValue arr(godot_autopilot::util::JsonValue::array_tag);
    for (auto& c : cats) {
        godot_autopilot::util::JsonValue item(godot_autopilot::util::JsonValue::object_tag);
        item["id"] = godot_autopilot::util::JsonValue(c);
        item["name"] = godot_autopilot::util::JsonValue(c);
        int count = 0;
        for (const auto& t : surface->catalog->get_all_tools()) {
            if (t.category == c) {
                ++count;
            }
        }
        item["tool_count"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(count));
        arr.PushBack(std::move(item));
    }
    j["categories"] = std::move(arr);
    return j;
}

static godot_autopilot::util::JsonValue meta_search_tools_impl(
    const godot_autopilot::util::JsonValue& args, const SurfacePtr& surface) {
    LogSystem::instance().log(LogLevel::Info, LogCategory::Tools, "search_tools called");

    std::string text;
    if (auto* q = args.Find("query"); q && q->IsString()) {
        text = q->GetString();
    }

    int64_t limit = 20;
    if (auto* limit_p = args.Find("limit"); limit_p && !limit_p->IsNull()) {
        if (!limit_p->IsInt() || limit_p->GetInt() < 0) {
            godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
            error["error"] = godot_autopilot::util::JsonValue("invalid parameter: limit must be a non-negative integer");
            return error;
        }
        limit = limit_p->GetInt();
    }

    bool categories = false;
    if (auto* categories_p = args.Find("categories"); categories_p && !categories_p->IsNull()) {
        if (!categories_p->IsBool()) {
            godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
            error["error"] = godot_autopilot::util::JsonValue("invalid parameter: categories must be a boolean");
            return error;
        }
        categories = categories_p->GetBool();
    }
    if (categories) {
        return meta_categories_impl(surface);
    }

    Bm25Index::SearchQuery query;
    query.text = text;

    bool has_category = false;
    if (auto* cat = args.Find("category")) {
        if (!cat->IsNull() && cat->IsString() && !cat->GetString().empty()) {
            query.category = cat->GetString();
            has_category = true;
        }
    }

    bool has_tags = false;
    if (auto* tags_val = args.Find("tags")) {
        if (!tags_val->IsNull() && tags_val->IsArray()) {
            std::vector<std::string> tags;
            for (auto& t : tags_val->GetArray()) {
                tags.push_back(t.GetString());
            }
            if (!tags.empty()) {
                query.tags = std::move(tags);
                has_tags = true;
            }
        }
    }

    if (text.empty() && !has_category && !has_tags) {
        auto all = surface->catalog->get_all_tools();
        std::size_t count = all.size();
        if (limit > 0 && static_cast<int64_t>(count) > limit) {
            count = static_cast<std::size_t>(limit);
        }
        godot_autopilot::util::JsonValue j(godot_autopilot::util::JsonValue::object_tag);
        godot_autopilot::util::JsonValue arr(godot_autopilot::util::JsonValue::array_tag);
        for (std::size_t i = 0; i < count; ++i) {
            godot_autopilot::util::JsonValue item(godot_autopilot::util::JsonValue::object_tag);
            item["name"] = godot_autopilot::util::JsonValue(all[i].name);
            item["score"] = godot_autopilot::util::JsonValue(0.0);
            arr.PushBack(std::move(item));
        }
        j["results"] = std::move(arr);
        LogSystem::instance().log(LogLevel::Info, LogCategory::Tools, "search_tools completed");
        return j;
    }

    query.max_results = limit == 0
        ? std::numeric_limits<int>::max()
        : static_cast<int>(std::min<int64_t>(limit, std::numeric_limits<int>::max()));
    auto results = surface->index->search(query);

    godot_autopilot::util::JsonValue j(godot_autopilot::util::JsonValue::object_tag);
    godot_autopilot::util::JsonValue arr(godot_autopilot::util::JsonValue::array_tag);
    for (auto& r : results) {
        godot_autopilot::util::JsonValue item(godot_autopilot::util::JsonValue::object_tag);
        item["name"] = godot_autopilot::util::JsonValue(r.name);
        item["score"] = godot_autopilot::util::JsonValue(r.score);
        arr.PushBack(std::move(item));
    }
    j["results"] = std::move(arr);
    LogSystem::instance().log(LogLevel::Info, LogCategory::Tools, "search_tools completed");
    return j;
}



godot_autopilot::util::JsonValue tool_detail_for(const std::string &name,
                                const SurfacePtr &surface) {
    godot_autopilot::util::JsonValue err(godot_autopilot::util::JsonValue::object_tag);
    if (name.empty()) {
        err["error"] = godot_autopilot::util::JsonValue("missing required parameter: name");
        return err;
    }
    if (!surface || !surface->registry || !surface->catalog) {
        err["error"] = godot_autopilot::util::JsonValue("tool surface unavailable");
        return err;
    }
    const std::optional<ToolAlias> alias = surface->registry->resolve_alias(name);
    const std::string canonical = alias ? alias->canonical : name;
    auto info = surface->catalog->get_tool(canonical);
    if (!info) {
        err["error"] = godot_autopilot::util::JsonValue("tool not found: " + canonical);
        return err;
    }

    godot_autopilot::util::JsonValue j(godot_autopilot::util::JsonValue::object_tag);
    godot_autopilot::util::JsonValue t(godot_autopilot::util::JsonValue::object_tag);
    t["name"] = godot_autopilot::util::JsonValue(info->name);
    t["description"] = godot_autopilot::util::JsonValue(info->description);
    t["category"] = godot_autopilot::util::JsonValue(info->category);
    godot_autopilot::util::JsonValue tags(godot_autopilot::util::JsonValue::array_tag);
    for (auto& tg : info->tags) {
        tags.PushBack(godot_autopilot::util::JsonValue(tg));
    }
    t["tags"] = std::move(tags);
    t["input_schema"] = info->input_schema;
    godot_autopilot::util::JsonValue examples(godot_autopilot::util::JsonValue::array_tag);
    for (const auto &example : info->examples) {
        examples.PushBack(godot_autopilot::util::JsonValue(example));
    }
    t["examples"] = std::move(examples);
    const char* se = "none";
    uint32_t flags = 0;
    if (auto tool = surface->registry->find_any(canonical)) {
        se = ::godot_autopilot::side_effect_name(
            ::godot_autopilot::side_effect_of(*tool));
        flags = tool->tool_flags();
    }
    t["side_effect"] = godot_autopilot::util::JsonValue(se);
    t["dynamic"] = godot_autopilot::util::JsonValue((flags & tool_flags::kDynamic) != 0);
    t["mutating"] = godot_autopilot::util::JsonValue((flags & tool_flags::kMutating) != 0);
    if (alias) {
        j["deprecated_alias"] = godot_autopilot::util::JsonValue(name);
        j["canonical_name"] = godot_autopilot::util::JsonValue(canonical);
        j["alias_removal_version"] = godot_autopilot::util::JsonValue(alias->removal_version);
        if (!alias->deprecated_since.empty()) {
            j["deprecated_since"] = godot_autopilot::util::JsonValue(alias->deprecated_since);
        }
        t["canonical_name"] = godot_autopilot::util::JsonValue(canonical);
        LogSystem::instance().log(
            LogLevel::Warning, LogCategory::Tools,
            "tool alias '" + name + "' resolved to '" + canonical + "'");
    }
    j["tool"] = std::move(t);
    return j;
}

godot_autopilot::util::JsonValue tool_detail_for(const std::string &name, ToolCatalog &catalog,
                                const std::shared_ptr<ToolRegistry> &registry) {
    (void)catalog;
    (void)registry;
    return tool_detail_for(name, acquire_tool_surface());
}

static godot_autopilot::util::JsonValue meta_get_tool_detail_impl(
    const godot_autopilot::util::JsonValue& args, const SurfacePtr& surface) {
    const auto *name_p = args.Find("name");
    const std::string name =
        name_p != nullptr && name_p->IsString() ? name_p->GetString() : std::string();
    godot_autopilot::util::JsonValue result = tool_detail_for(name, surface);
    if (result.Find("error") == nullptr) {
        LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
                                  "get_tool_detail completed");
    }
    return result;
}

static void publish_surface(const std::shared_ptr<ToolRegistry>& registry,
                            ToolCatalog *catalog_view, Bm25Index *index_view) {
    const auto derived_start = std::chrono::steady_clock::now();
    auto snapshot_catalog = std::make_shared<ToolCatalog>();
    auto snapshot_index = std::make_shared<Bm25Index>();
    std::vector<ToolInfo> catalog_tools;
    std::vector<Bm25Index::Entry> index_entries;
    for (const auto& t : registry->all_any()) {
        catalog_tools.push_back(make_tool_info(*t));
        index_entries.push_back({t->meta().name, t->meta().description,
                                 t->meta().category, t->meta().tags});
    }
    const auto aliases = registry->alias_map();
    snapshot_catalog->replace_tools(catalog_tools);
    snapshot_catalog->replace_aliases(aliases);
    snapshot_index->replace_entries(index_entries);

    auto handlers = std::make_shared<dispatch::HandlerMap>();
    auto meta_handlers = std::make_shared<dispatch::HandlerMap>();
    for (const auto& t : registry->all()) {
        std::string name = t->meta().name;
        (*handlers)[name] = [name, registry](const godot_autopilot::util::JsonValue& a) -> godot_autopilot::util::JsonValue {
            return registry->find(name)->execute(a);
        };
    }
    for (const auto& t : registry->all_meta()) {
        std::string name = t->meta().name;
        (*meta_handlers)[name] = [name, registry](const godot_autopilot::util::JsonValue& a) -> godot_autopilot::util::JsonValue {
            return registry->find_meta(name)->execute(a);
        };
    }

    auto gcp_catalog = std::make_shared<std::vector<gda::control::CatalogEntry>>();
    for (const ToolInfo& info : catalog_tools) {
        gda::control::CatalogEntry entry;
        entry.name = info.name;
        entry.description = info.description;
        entry.category = info.category;
        entry.tags = info.tags;
        entry.mutating = info.mutating;
        SideEffect effect = SideEffect::None;
        if (auto tool = registry->find_any(info.name)) {
            effect = side_effect_of(*tool);
        }
        entry.high_risk = confirmation::required_for(effect);
        for (const auto& alias : aliases) {
            if (alias.second == info.name) {
                entry.aliases.push_back(alias.first);
            }
        }
        gcp_catalog->push_back(std::move(entry));
    }

    auto param_types = std::make_shared<ParamTypeView>();
    for (const auto& t : registry->all_any()) {
        const auto *spec_tool = dynamic_cast<const SpecTool *>(t.get());
        if (spec_tool == nullptr) {
            continue;
        }
        auto &types = (*param_types)[t->meta().name];
        for (const ParamSpec &param : spec_tool->spec().params) {
            types[param.name] = param.type;
        }
    }

    auto next = std::make_shared<ToolSurface>();
    next->registry = registry;
    next->catalog = std::move(snapshot_catalog);
    next->index = std::move(snapshot_index);
    next->handlers = std::move(handlers);
    next->meta_handlers = std::move(meta_handlers);
    next->gcp_catalog = std::move(gcp_catalog);
    next->param_types = std::move(param_types);
    next->port = g_port;
    publish_tool_surface(std::move(next));

    if (catalog_view != nullptr) {
        catalog_view->replace_tools(catalog_tools);
        catalog_view->replace_aliases(aliases);
    }
    if (index_view != nullptr) {
        index_view->replace_entries(index_entries);
    }
    const int64_t derived_duration_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - derived_start)
            .count();
    monitor::lifecycle(
        "registry_refresh_derived",
        monitor::build_attrs(
            {{"tools", std::to_string(registry->all_any().size())},
             {"handlers", std::to_string(registry->all().size())},
             {"meta_handlers", std::to_string(registry->all_meta().size())},
             {"duration_ms", std::to_string(derived_duration_ms)}}));
}

void refresh_derived(const std::shared_ptr<ToolRegistry>& registry,
                     ToolCatalog& catalog, Bm25Index& index) {
    publish_surface(registry, &catalog, &index);
}

static std::shared_ptr<ToolRegistry> build_registry(int port) {

    auto registry = std::make_shared<ToolRegistry>();
    const auto registry_start = std::chrono::steady_clock::now();

    {
        ToolSpec spec = ToolSpec::builder()
                            .name("system_status")
                            .desc("Get server status info")
                            .category("System")
                            .tags({"status", "info"})
                            .side_effect(SideEffect::None)
                            .flags(tool_flags::kHealthProbe)
                            .build();
        spec.handler = [port, registry, start = std::chrono::steady_clock::now()](const godot_autopilot::util::JsonValue&) -> godot_autopilot::util::JsonValue {
            auto uptime = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - start).count();
            godot_autopilot::util::JsonValue status(godot_autopilot::util::JsonValue::object_tag);
            status["version"] = godot_autopilot::util::JsonValue(GDA_VERSION);
            status["port"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(port));
            status["uptime_seconds"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(uptime));
            status["running"] = godot_autopilot::util::JsonValue(true);
            status["tool_count"] =
                godot_autopilot::util::JsonValue(static_cast<int64_t>(registry->all_any().size()));
            godot_autopilot::util::JsonValue main_thread(godot_autopilot::util::JsonValue::object_tag);
            main_thread["last_drain_age_ms"] =
                godot_autopilot::util::JsonValue(static_cast<int64_t>(-1));
            main_thread["queue_depth"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(0));
            main_thread["queue_cancelled"] =
                godot_autopilot::util::JsonValue(static_cast<int64_t>(0));
            main_thread["queue_rejected_full"] =
                godot_autopilot::util::JsonValue(static_cast<int64_t>(0));
            main_thread["oldest_pending_ms"] =
                godot_autopilot::util::JsonValue(static_cast<int64_t>(-1));
            if (runtime_ops::has_editor_queue()) {
                CommandQueue &queue = get_editor_queue();
                const CommandQueue::Stats queue_stats = queue.stats();
                status["queue_depth"] =
                    godot_autopilot::util::JsonValue(static_cast<int64_t>(queue_stats.pending));
                main_thread["last_drain_age_ms"] =
                    godot_autopilot::util::JsonValue(queue.last_drain_age_ms());
                main_thread["queue_depth"] =
                    godot_autopilot::util::JsonValue(static_cast<int64_t>(queue_stats.pending));
                main_thread["queue_cancelled"] =
                    godot_autopilot::util::JsonValue(static_cast<int64_t>(queue_stats.cancelled));
                main_thread["queue_rejected_full"] = godot_autopilot::util::JsonValue(
                    static_cast<int64_t>(queue_stats.rejected_full));
                main_thread["oldest_pending_ms"] =
                    godot_autopilot::util::JsonValue(queue.oldest_pending_age_ms());
            } else {
                status["queue_depth"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(0));
            }
            status["main_thread"] = std::move(main_thread);
            godot_autopilot::util::JsonValue r(godot_autopilot::util::JsonValue::object_tag);
            r["result"] = std::move(status);
            return r;
        };
        spec.raw_schema = schema::build_schema({});
        registry->add(make_spec_tool(with_aliases(
            std::move(spec),
            {ToolAlias{"ping", "system_status", {},
                       [](const godot_autopilot::util::JsonValue &) {
                         godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
                         out["result"] = godot_autopilot::util::JsonValue("pong");
                         return out;
                       },
                       tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion}})));
    }

    auto add_domain_tools = [&registry](auto& make_fn) {
        for (auto& t : make_fn()) {
            registry->add(std::move(t));
        }
    };

    add_domain_tools(group_tools::make_tools);
    add_domain_tools(capture_tools::make_tools);
    add_domain_tools(spriteframes_tools::make_tools);
    add_domain_tools(config_tools::make_tools);
    add_domain_tools(csharp_bridge_tools::make_tools);
    add_domain_tools(debug_tools::make_tools);
    add_domain_tools(audio_tools::make_tools);
    add_domain_tools(render_tools::make_tools);
    add_domain_tools(display_tools::make_tools);
    add_domain_tools(editor_tools::make_tools);
    add_domain_tools(input_tools::make_tools);
    add_domain_tools(image_tools::make_tools);
    add_domain_tools(mesh_tools::make_tools);
    add_domain_tools(os_tools::make_tools);
    add_domain_tools(physics_tools::make_tools);
    add_domain_tools(scene_tools::make_tools);
    add_domain_tools(scene_tree_tools::make_tools);
    add_domain_tools(resource_tools::make_tools);
    add_domain_tools(script_tools::make_tools);
    add_domain_tools(nav_tools::make_tools);
    add_domain_tools(text_tools::make_tools);
    add_domain_tools(tilemap_tools::make_tools);
    add_domain_tools(tileset_tools::make_tools);
    add_domain_tools(input_map_tools::make_tools);
    add_domain_tools(debugger_tools::make_tools);
    add_domain_tools(doc_tools::make_tools);
    add_domain_tools(game_tools::make_tools);
    add_domain_tools(property_tools::make_tools);
    add_domain_tools(log_tools::make_tools);
    add_domain_tools(animation_tools::make_tools);
    add_domain_tools(theme_tools::make_tools);
    add_domain_tools(test_tools::make_tools);
    add_domain_tools(analyze_tools::make_tools);
    add_domain_tools(monitor_tools::make_tools);
    add_domain_tools(gridmap_tools::make_tools);
    add_domain_tools(tween_tools::make_tools);

    {
        ToolSpec spec = ToolSpec::builder()
                            .name("search_tools")
                            .desc("Search available tools by query, category or tags; categories=true lists categories with tool counts")
                            .category("Meta")
                            .tags({"search", "discovery"})
                            .side_effect(SideEffect::None)
                            .flags(tool_flags::kMeta)
                            .build();
        spec.handler = [](const godot_autopilot::util::JsonValue& args) {
            const SurfacePtr surface = acquire_tool_surface();
            if (!surface || !surface->catalog || !surface->index) {
                godot_autopilot::util::JsonValue error(godot_autopilot::util::JsonValue::object_tag);
                error["error"] = godot_autopilot::util::JsonValue("tool surface unavailable");
                return error;
            }
            return meta_search_tools_impl(args, surface);
        };
        godot_autopilot::util::JsonValue s(godot_autopilot::util::JsonValue::object_tag);
        s["type"] = godot_autopilot::util::JsonValue("object");
        godot_autopilot::util::JsonValue props(godot_autopilot::util::JsonValue::object_tag);
        godot_autopilot::util::JsonValue q_prop(godot_autopilot::util::JsonValue::object_tag);
        q_prop["type"] = godot_autopilot::util::JsonValue("string");
        q_prop["description"] = godot_autopilot::util::JsonValue("Search query; omit or pass an empty string to enumerate all tools");
        props["query"] = std::move(q_prop);
        godot_autopilot::util::JsonValue l_prop(godot_autopilot::util::JsonValue::object_tag);
        l_prop["type"] = godot_autopilot::util::JsonValue("integer");
        l_prop["description"] = godot_autopilot::util::JsonValue("Maximum number of results; 0 returns all tools");
        l_prop["default"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(20));
        l_prop["minimum"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(0));
        props["limit"] = std::move(l_prop);
        godot_autopilot::util::JsonValue c_prop(godot_autopilot::util::JsonValue::object_tag);
        c_prop["type"] = godot_autopilot::util::JsonValue("string");
        c_prop["description"] = godot_autopilot::util::JsonValue("Filter by category");
        props["category"] = std::move(c_prop);
        godot_autopilot::util::JsonValue t_prop(godot_autopilot::util::JsonValue::object_tag);
        t_prop["type"] = godot_autopilot::util::JsonValue("array");
        godot_autopilot::util::JsonValue ti(godot_autopilot::util::JsonValue::object_tag);
        ti["type"] = godot_autopilot::util::JsonValue("string");
        t_prop["items"] = std::move(ti);
        t_prop["description"] = godot_autopilot::util::JsonValue("Filter by tags");
        props["tags"] = std::move(t_prop);
        godot_autopilot::util::JsonValue cat_prop(godot_autopilot::util::JsonValue::object_tag);
        cat_prop["type"] = godot_autopilot::util::JsonValue("boolean");
        cat_prop["description"] = godot_autopilot::util::JsonValue(
            "When true return the category list with per-category tool counts instead of tool results");
        props["categories"] = std::move(cat_prop);
        s["properties"] = std::move(props);
        s["required"] = godot_autopilot::util::JsonValue(godot_autopilot::util::JsonValue::array_tag);
        spec.raw_schema = std::move(s);
        registry->add(make_spec_tool(with_aliases(
            std::move(spec),
            {ToolAlias{"list_categories", "search_tools",
                       [](const godot_autopilot::util::JsonValue &) {
                         godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
                         out["categories"] = godot_autopilot::util::JsonValue(true);
                         out["limit"] = godot_autopilot::util::JsonValue(static_cast<int64_t>(0));
                         return out;
                       },
                       {}, tool_lifecycle::kDeprecatedSince, tool_lifecycle::kRemovalVersion}})));
    }

    {
        ToolSpec spec = ToolSpec::builder()
                            .name("get_tool_detail")
                            .desc("Get complete schema for one tool")
                            .category("Meta")
                            .tags({"detail", "schema"})
                            .side_effect(SideEffect::None)
                            .flags(tool_flags::kMeta)
                            .build();
        spec.handler = [](const godot_autopilot::util::JsonValue& args) {
            return meta_get_tool_detail_impl(args, acquire_tool_surface());
        };
        spec.raw_schema = schema::build_schema({
            {"name", "string", "Tool name (e.g. get_scene_tree, search_tools)", true},
        });
        registry->add(make_spec_tool(std::move(spec)));
    }

    {
        ToolSpec spec = ToolSpec::builder()
                            .name("code_execute")
                            .desc("Execute arbitrary GDScript code. The source code is wrapped in a script that extends Node, compiled, attached to a temporary node, and executed. Returns the function result serialized as JSON. Without a line-start `func ` definition the source is inlined inside the entry-function body: write straight-line code ending in return. When any non-comment line starts with `func ` (leading spaces/tabs stripped; `#` and `//` comment lines ignored) the whole source is preserved verbatim and function_name (default _run) selects the entry point, with a `func <name>(): pass` stub appended when the named entry is missing. Detection needs `func ` with a trailing space: `func<TAB>name():` or `func(` do not switch modes and are rejected in single-function mode; mixing tab and space indentation is rejected. Execution environment exposes SceneRoot (the edited scene root node) for node access; see SceneRoot.get_node(\"Child\").")
                            .category("System")
                            .tags({"code", "execute", "script", "gdscript"})
                            .side_effect(SideEffect::CodeExecute)
                            .flags(tool_flags::kMeta | tool_flags::kLongBlocking)
                            .build();
        spec.handler = [](const godot_autopilot::util::JsonValue& a) { return code_exec_ops::handle_code_execute(a); };
        godot_autopilot::util::JsonValue s(godot_autopilot::util::JsonValue::object_tag);
        s["type"] = godot_autopilot::util::JsonValue("object");
        godot_autopilot::util::JsonValue props(godot_autopilot::util::JsonValue::object_tag);
        godot_autopilot::util::JsonValue sc(godot_autopilot::util::JsonValue::object_tag);
        sc["type"] = godot_autopilot::util::JsonValue("string");
        sc["description"] = godot_autopilot::util::JsonValue("GDScript source code");
        props["source_code"] = std::move(sc);
        godot_autopilot::util::JsonValue fn(godot_autopilot::util::JsonValue::object_tag);
        fn["type"] = godot_autopilot::util::JsonValue("string");
        fn["description"] = godot_autopilot::util::JsonValue("Function name to call (default: _run)");
        props["function_name"] = std::move(fn);
        godot_autopilot::util::JsonValue tm(godot_autopilot::util::JsonValue::object_tag);
        const int64_t code_exec_max_timeout_ms =
            static_cast<int64_t>(code_exec_ops::max_timeout_ms());
        const int64_t code_exec_default_timeout_ms =
            code_exec_max_timeout_ms < 5000 ? code_exec_max_timeout_ms : 5000;
        tm["type"] = godot_autopilot::util::JsonValue("integer");
        tm["description"] = godot_autopilot::util::JsonValue(
            "Execution timeout in milliseconds (max " +
            std::to_string(code_exec_max_timeout_ms) + ")");
        tm["default"] = godot_autopilot::util::JsonValue(code_exec_default_timeout_ms);
        tm["maximum"] = godot_autopilot::util::JsonValue(code_exec_max_timeout_ms);
        props["timeout_ms"] = std::move(tm);
        godot_autopilot::util::JsonValue ao(godot_autopilot::util::JsonValue::object_tag);
        ao["type"] = godot_autopilot::util::JsonValue("boolean");
        ao["description"] = godot_autopilot::util::JsonValue("Automatically set owner on nodes created during execution so they are saved with the scene (default true)");
        props["auto_owner"] = std::move(ao);
        godot_autopilot::util::JsonValue confirm_prop(godot_autopilot::util::JsonValue::object_tag);
        confirm_prop["type"] = godot_autopilot::util::JsonValue("boolean");
        confirm_prop["description"] = godot_autopilot::util::JsonValue(
            "Confirm arbitrary code execution after reviewing the source");
        props["confirm"] = std::move(confirm_prop);
        s["properties"] = std::move(props);
        godot_autopilot::util::JsonValue req(godot_autopilot::util::JsonValue::array_tag);
        req.PushBack(godot_autopilot::util::JsonValue("source_code"));
        s["required"] = std::move(req);
        spec.raw_schema = std::move(s);
        registry->add(make_spec_tool(std::move(spec)));
    }

    {
        std::lock_guard<std::mutex> lock(dynamic_specs::mutex());
        if (!dynamic_specs::enabled().load()) {
            LogSystem::instance().log_detailed(
                LogLevel::Info, LogCategory::Tools,
                "dynamic tools skipped while disabled",
                "reason=disabled");
        } else {
            for (const auto& spec : dynamic_specs::store()) {
                if (registry->find_any(spec.name) != nullptr) {
                    LogSystem::instance().log_detailed(
                        LogLevel::Warning, LogCategory::Tools,
                        "user tool '" + spec.name +
                            "' skipped: name collides with a built-in tool",
                        "tool=" + spec.name +
                            " params=" + std::to_string(spec.params.size()) +
                            " reason=collision");
                    continue;
                }
                registry->add(make_spec_tool(spec));
            }
        }
    }

    audit_destructive_declarations(*registry);

    const int64_t registry_duration_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - registry_start)
            .count();
    monitor::lifecycle(
        "registry_build",
        monitor::build_attrs(
            {{"tools", std::to_string(registry->all_any().size())},
             {"duration_ms", std::to_string(registry_duration_ms)}}));

    return registry;
}

ToolSurfaceMode resolve_tool_surface() {
    const char *raw = std::getenv("GODOT_AUTOPILOT_TOOL_SURFACE");
    if (raw == nullptr || *raw == '\0') {
        return ToolSurfaceMode::Meta;
    }
    const std::string value(raw);
    if (value == "full") {
        return ToolSurfaceMode::Full;
    }
    if (value != "meta") {
        LogSystem::instance().log(
            LogLevel::Warning, LogCategory::Tools,
            "unknown GODOT_AUTOPILOT_TOOL_SURFACE '" + value +
                "'; falling back to meta");
    }
    return ToolSurfaceMode::Meta;
}

bool tool_result_is_error(const godot_autopilot::util::JsonValue &result) {
    return godot_autopilot::util::is_error(result);
}

void refresh_dynamic_tools() {
    const SurfacePtr current = acquire_tool_surface();
    if (!current || !current->registry) {
        return;
    }
    g_port = current->port;
    auto registry = build_registry(g_port);
    publish_surface(registry, g_legacy_catalog_view, g_legacy_index_view);
    std::size_t dynamic_count = 0;
    {
        std::lock_guard<std::mutex> lock(dynamic_specs::mutex());
        dynamic_count = dynamic_specs::store().size();
    }
    monitor::lifecycle(
        "registry_refresh_dynamic",
        monitor::build_attrs({{"dynamic_tools", std::to_string(dynamic_count)}}));
}

std::shared_ptr<ToolRegistry> install_tool_handlers(CommandQueue &queue, ToolCatalog &catalog,
                                         Bm25Index &index, int port,
                                         ToolSurfaceMode surface) {
    (void)queue;
    (void)surface;
    install_domain_hooks();
    g_legacy_catalog_view = &catalog;
    g_legacy_index_view = &index;
    g_port = port;
    auto registry = build_registry(port);
    publish_surface(registry, &catalog, &index);
    const auto count = catalog.size();
    LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
        std::to_string(count) + " tools registered via registry");
    monitor::lifecycle(
        "tools_registered",
        monitor::build_attrs({{"count", std::to_string(count)}}));
    return registry;
}

std::shared_ptr<ToolRegistry> install_tool_handlers(CommandQueue &queue, int port,
                                         ToolSurfaceMode surface) {
    (void)queue;
    (void)surface;
    install_domain_hooks();
    g_legacy_catalog_view = nullptr;
    g_legacy_index_view = nullptr;
    g_port = port;
    auto registry = build_registry(port);
    publish_surface(registry, nullptr, nullptr);
    const auto count = registry->all_any().size();
    LogSystem::instance().log(LogLevel::Info, LogCategory::Tools,
        std::to_string(count) + " tools registered via registry");
    monitor::lifecycle(
        "tools_registered",
        monitor::build_attrs({{"count", std::to_string(count)}}));
    return registry;
}

std::shared_ptr<ToolRegistry> get_active_registry() {
    const SurfacePtr surface = acquire_tool_surface();
    if (!surface) {
        return nullptr;
    }
    return std::const_pointer_cast<ToolRegistry>(surface->registry);
}

void clear_active_registry() {
    g_legacy_catalog_view = nullptr;
    g_legacy_index_view = nullptr;
    clear_tool_surface();
}


}
