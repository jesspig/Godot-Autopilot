#ifndef GODOT_AUTOPILOT_RID_REGISTRY_HPP
#define GODOT_AUTOPILOT_RID_REGISTRY_HPP

#include <cstdint>
#include <string>

#include <godot_cpp/variant/rid.hpp>
#include "util/error_util.hpp"
#include "util/json_value.hpp"
#include <unordered_map>

namespace godot_autopilot {
namespace util {

class RidStore {
public:
  int64_t store(const godot::RID &rid) {
    int64_t id = rid.get_id();
    map[id] = rid;
    return id;
  }

  godot::RID get(int64_t id) const {
    auto it = map.find(id);
    if (it != map.end())
      return it->second;
    return godot::RID();
  }

  bool contains(int64_t id) const { return map.find(id) != map.end(); }

  bool erase(int64_t id) { return map.erase(id) > 0; }

private:
  std::unordered_map<int64_t, godot::RID> map;
};

template <typename Domain> inline RidStore &rid_store() {
  static RidStore store;
  return store;
}

inline std::string unresolved_rid_hint(const char *key) {
  return std::string("missing or invalid required parameter: ") + key +
         " — pass the GDA RID store handle returned by an earlier tool result "
         "(for example physics_query intersect_ray space_rid or "
         "get_physics_2d_space_direct_state space_rid), not an engine raw RID "
         "id from engine_raw_rid or a physics query hit rid";
}

inline godot_autopilot::util::JsonValue rid_required_error(const char *key) {
  return util::error_json(unresolved_rid_hint(key));
}

template <typename Domain>
inline godot::RID resolve_rid(const godot_autopilot::util::JsonValue &args, const char *key) {
  auto *it = args.Find(key);
  if (!it || !it->IsNumber())
    return godot::RID();
  return rid_store<Domain>().get(it->GetInt());
}

} // namespace util
} // namespace godot_autopilot

#endif
