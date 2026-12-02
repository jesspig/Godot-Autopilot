#include "core/storage/legacy_store.hpp"

#include <exception>
#include <string>
#include <utility>

#include "core/path_util.hpp"

namespace godot_autopilot {

namespace {

constexpr const char *kLegacyDirPath = "user://godot_autopilot";
constexpr const char *kLegacyConfigFileName = "config.json";

} // namespace

std::string LegacyStore::legacy_config_path() {
  return join_path(kLegacyDirPath, kLegacyConfigFileName);
}

bool LegacyStore::should_fallback_to_legacy(bool primary_present,
                                            bool legacy_present) {
  return !primary_present && legacy_present;
}

bool LegacyStore::select_config_value(const std::string &primary_json,
                                      const std::string &legacy_json,
                                      const char *key, godot_autopilot::util::JsonValue &out,
                                      bool &from_legacy, std::string &error) {
  error.clear();
  from_legacy = false;
  if (!primary_json.empty()) {
    godot_autopilot::util::JsonValue::Object primary_object;
    bool primary_parsed = false;
    try {
      godot_autopilot::util::JsonValue parsed = godot_autopilot::util::JsonValue::Parse(primary_json);
      if (parsed.IsObject()) {
        primary_object = std::move(parsed.GetObject());
        primary_parsed = true;
      } else {
        error = "primary config root is not a JSON object";
      }
    } catch (const godot_autopilot::util::JsonError &e) {
      error = std::string("primary config parse failed: ") +
              std::string(e.what());
    } catch (const std::exception &e) {
      error = std::string("primary config parse failed: ") + e.what();
    } catch (...) {
      error = "primary config parse failed: unknown exception";
    }
    if (primary_parsed) {
      const godot_autopilot::util::JsonValue document(std::move(primary_object));
      const godot_autopilot::util::JsonValue *found = document.Find(key);
      if (found != nullptr) {
        out = *found;
        return true;
      }
    }
  }
  if (legacy_json.empty()) {
    return false;
  }
  try {
    godot_autopilot::util::JsonValue parsed = godot_autopilot::util::JsonValue::Parse(legacy_json);
    if (!parsed.IsObject()) {
      if (!error.empty()) {
        error += "; ";
      }
      error += "legacy config root is not a JSON object";
      return false;
    }
    const godot_autopilot::util::JsonValue document(std::move(parsed.GetObject()));
    const godot_autopilot::util::JsonValue *found = document.Find(key);
    if (found == nullptr) {
      return false;
    }
    out = *found;
    from_legacy = true;
    return true;
  } catch (const godot_autopilot::util::JsonError &e) {
    if (!error.empty()) {
      error += "; ";
    }
    error += std::string("legacy config parse failed: ") +
            std::string(e.what());
  } catch (const std::exception &e) {
    if (!error.empty()) {
      error += "; ";
    }
    error += std::string("legacy config parse failed: ") + e.what();
  } catch (...) {
    if (!error.empty()) {
      error += "; ";
    }
    error += "legacy config parse failed: unknown exception";
  }
  return false;
}

} // namespace godot_autopilot
