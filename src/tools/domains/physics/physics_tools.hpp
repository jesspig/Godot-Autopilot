#ifndef GODOT_AUTOPILOT_PHYSICS_TOOLS_HPP
#define GODOT_AUTOPILOT_PHYSICS_TOOLS_HPP

#include "util/json_value.hpp"
#include <memory>
#include <string>
#include <vector>

#include "tools/domains/physics/physics_ops.hpp"
#include <tools/base/tool_spec.hpp>
#include <tools/base/tool_lifecycle.hpp>

namespace godot_autopilot {
namespace physics_tools {

namespace {

const std::vector<ParamSpec> kGetPhysics2dSpaceDirectStateParams = {
    {"space_rid", "integer", "Required. RID of the 2D physics space to inspect; it must be active and attached to a scene or the call fails", true},
};

const std::vector<ParamSpec> kPhysicsQueryParams = {
    {"dimension", "integer", "Required. Physics dimension as an integer: 2 runs the query against PhysicsServer2D with Vector2 {x, y} positions and Transform2D objects, 3 runs it against PhysicsServer3D with Vector3 {x, y, z} positions and Transform3D objects; any other value is rejected with the expected dimensions", true},
    {"mode", "string", "Required. Query mode: 'intersect_point', 'intersect_ray', 'intersect_shape', 'cast_motion', 'collide_shape', 'rest_info', 'test_motion', 'contacts' or 'area_overlaps'; the mode decides which of the remaining parameters are required", true},
    {"space_rid", "integer", "Required for every space query except dimension 2 intersect_ray: RID of the 2D or 3D physics space, which must be active and attached to a scene. For dimension 2 intersect_ray it may be omitted to auto-detect the World2D space of the edited scene root's SubViewport inside the editor process, which is separate from the running game's physics world", false},
    {"shape_rid", "integer", "Required for intersect_shape, cast_motion, collide_shape and rest_info: RID of the probe shape, e.g. from create_physics_2d_circle_shape or create_physics_3d_sphere_shape", false},
    {"body_rid", "integer", "Required for test_motion and contacts: RID of the physics body, e.g. from create_physics_2d_body, create_physics_3d_body or get_physics_node_rid", false},
    {"area_rid", "integer", "area_overlaps: RID of a physics area attached to an Area2D/Area3D node; mutually exclusive with node_path. Server-only areas without a node cannot report overlaps", false},
    {"node_path", "string", "area_overlaps: scene path of an Area2D (dimension 2) or Area3D (dimension 3) node in the edited scene; mutually exclusive with area_rid", false},
    {"position", "object", "intersect_point: query point as a Vector2 {x, y} for dimension 2 or a Vector3 {x, y, z} for dimension 3", false},
    {"from", "object", "intersect_ray and test_motion: ray origin or motion start. intersect_ray takes a Vector2 or Vector3 point; test_motion takes a Transform2D {origin, rotation, scale} or Transform3D {basis, origin}, or a plain Vector2/Vector3 position used as the transform origin, depending on dimension", false},
    {"to", "object", "intersect_ray: ray destination as a Vector2 {x, y} for dimension 2 or a Vector3 {x, y, z} for dimension 3", false},
    {"motion", "object", "Sweep vector for intersect_shape and cast_motion, and the motion vector for test_motion: a Vector2 {x, y} for dimension 2 or a Vector3 {x, y, z} for dimension 3; cast_motion and test_motion require it", false},
    {"transform", "object", "intersect_shape, cast_motion, collide_shape and rest_info: placement of the probe shape, a Transform2D object with origin {x, y}, rotation and scale {x, y} for dimension 2, or a Transform3D object with basis rows and origin {x, y, z} for dimension 3; a plain Vector2/Vector3 position is also accepted as the transform origin", false},
    {"margin", "number", "test_motion: extra collision margin around the moving body; defaults to the engine value", false},
    {"collide_separation_ray", "boolean", "test_motion: treat separation ray shapes as collidable; default false", false},
    {"recovery_as_collision", "boolean", "test_motion: report depenetration recovery as a collision; default false", false},
    {"collision_mask", "integer", "Space and shape queries: layer mask (bitfield) restricting which layers are hit; default is all layers", false},
    {"exclude", "array", "Array of RID ids to skip during the query, e.g. [12345]; for test_motion these are excluded bodies", false},
    {"collide_with_bodies", "boolean", "Whether physics bodies are hit; default true", false},
    {"collide_with_areas", "boolean", "Whether areas are hit; default false", false},
    {"hit_from_inside", "boolean", "intersect_ray: whether shapes the ray starts inside of are reported; default false", false},
    {"hit_back_faces", "boolean", "intersect_ray for dimension 3: whether back faces of double-sided geometry are hit; default false", false},
    {"max_results", "integer", "intersect_point, intersect_shape and collide_shape: maximum number of hits or contact points to return; default 32, clamped to 1-4096 (values outside the range are clamped rather than rejected)", false},
};

const std::vector<ParamSpec> kCreatePhysics2dBodyParams = {};

const std::vector<ParamSpec> kSetPhysics2dBodyModeParams = {
    {"rid", "integer", "Required. RID of the 2D physics body, e.g. from create_physics_2d_body", true},
    {"mode", "number", "Required. Body mode enum index: 0=static, 1=kinematic, 2=rigid, 3=rigid_linear; only rigid modes react to forces and impulses", true},
};

const std::vector<ParamSpec> kApplyPhysics2dBodyForceParams = {
    {"rid", "integer", "Required. RID of the 2D physics body, e.g. from create_physics_2d_body", true},
    {"force", "object", "Required. Force vector as a Vector2 object with x and y fields; applied to the center of mass when position is omitted", true},
    {"position", "object", "Optional. Force application point as a Vector2 object with x and y fields; omitting it applies a central force", false},
};

const std::vector<ParamSpec> kApplyPhysics2dBodyImpulseParams = {
    {"rid", "integer", "Required. RID of the 2D physics body, e.g. from create_physics_2d_body", true},
    {"impulse", "object", "Required. Impulse vector as a Vector2 object with x and y fields; applied to the center of mass when position is omitted", true},
    {"position", "object", "Optional. Impulse application point as a Vector2 object with x and y fields; off-center impulses add rotation", false},
};

const std::vector<ParamSpec> kSetPhysics2dBodyStateParams = {
    {"rid", "integer", "Required. RID of the 2D physics body, e.g. from create_physics_2d_body", true},
    {"state", "number", "Required. Body state enum index: 0=transform, 1=linear_vel, 2=angular_vel, 3=sleeping, 4=can_sleep", true},
    {"value", "json", "Required. New state value matching the state: a transform object (origin/rotation/scale) for 0, a Vector2 object for 1 and 2, a boolean for 3 and 4", true},
};

const std::vector<ParamSpec> kGetPhysics2dBodyStateParams = {
    {"rid", "integer", "Required. RID of the 2D physics body, e.g. from create_physics_2d_body", true},
    {"state", "number", "Required. Body state enum index: 0=transform, 1=linear_vel, 2=angular_vel, 3=sleeping, 4=can_sleep", true},
};

const std::vector<ParamSpec> kCreatePhysics2dJointParams = {
    {"type", "string", "Required. Joint kind: 'pin', 'groove' or 'damped_spring'; each kind needs its own parameter set (see below)", true},
    {"anchor", "object", "Optional. Pin joint anchor as a Vector2 object with x and y fields (used for type='pin')", false},
    {"body_a", "integer", "Optional. RID id of the first body, e.g. from create_physics_2d_body", false},
    {"body_b", "integer", "Optional. RID id of the second body; the joint connects body A to the world when omitted", false},
    {"groove1_a", "object", "Optional. First groove point as a Vector2 object (used for type='groove')", false},
    {"groove2_a", "object", "Optional. Second groove point as a Vector2 object (used for type='groove')", false},
    {"anchor_b", "object", "Optional. Groove joint anchor on body B as a Vector2 object (used for type='groove')", false},
    {"anchor_a", "object", "Optional. Damped spring anchor on body A as a Vector2 object (used for type='damped_spring')", false},
};

const std::vector<ParamSpec> kCreatePhysics2dAreaParams = {};

const std::vector<ParamSpec> kSetPhysics2dAreaMonitorableParams = {
    {"rid", "integer", "Required. RID of the 2D physics area, e.g. from create_physics_2d_area", true},
    {"monitorable", "boolean", "Required. True lets other areas monitor this area for overlap detection; bodies are unaffected", true},
};

const std::vector<ParamSpec> kCreatePhysics2dCircleShapeParams = {};

const std::vector<ParamSpec> kSetPhysics2dShapeDataParams = {
    {"rid", "integer", "Required. RID of the 2D shape, e.g. from create_physics_2d_circle_shape", true},
    {"data", "object", "Required. Shape geometry object, e.g. {'radius': 10} for a circle", true},
};

const std::vector<ParamSpec> kGetPhysics3dSpaceDirectStateParams = {
    {"space_rid", "integer", "Required. RID of the 3D physics space to inspect; it must be active and attached to a scene or the call fails", true},
};

const std::vector<ParamSpec> kCreatePhysics3dBodyParams = {};

const std::vector<ParamSpec> kSetPhysics3dBodyModeParams = {
    {"rid", "integer", "Required. RID of the 3D physics body, e.g. from create_physics_3d_body", true},
    {"mode", "number", "Required. Body mode enum index: 0=static, 1=kinematic, 2=rigid, 3=rigid_linear; only rigid modes react to forces and impulses", true},
};

const std::vector<ParamSpec> kApplyPhysics3dBodyForceParams = {
    {"rid", "integer", "Required. RID of the 3D physics body, e.g. from create_physics_3d_body", true},
    {"force", "object", "Required. Force vector as a Vector3 object with x, y and z fields; applied to the center of mass when position is omitted", true},
    {"position", "object", "Optional. Force application point as a Vector3 object with x, y and z fields; omitting it applies a central force", false},
};

const std::vector<ParamSpec> kApplyPhysics3dBodyImpulseParams = {
    {"rid", "integer", "Required. RID of the 3D physics body, e.g. from create_physics_3d_body", true},
    {"impulse", "object", "Required. Impulse vector as a Vector3 object with x, y and z fields; applied to the center of mass when position is omitted", true},
    {"position", "object", "Optional. Impulse application point as a Vector3 object with x, y and z fields; off-center impulses add rotation", false},
};

const std::vector<ParamSpec> kSetPhysics3dBodyStateParams = {
    {"rid", "integer", "Required. RID of the 3D physics body, e.g. from create_physics_3d_body", true},
    {"state", "number", "Required. Body state enum index: 0=transform, 1=linear_vel, 2=angular_vel, 3=sleeping, 4=can_sleep", true},
    {"value", "json", "Required. New state value matching the state: a transform object (basis/origin) for 0, a Vector3 object for 1 and 2, a boolean for 3 and 4", true},
};

const std::vector<ParamSpec> kGetPhysics3dBodyStateParams = {
    {"rid", "integer", "Required. RID of the 3D physics body, e.g. from create_physics_3d_body", true},
    {"state", "number", "Required. Body state enum index: 0=transform, 1=linear_vel, 2=angular_vel, 3=sleeping, 4=can_sleep", true},
};

const std::vector<ParamSpec> kCreatePhysics3dJointParams = {
    {"type", "string", "Required. Joint kind: 'pin', 'hinge', 'slider', 'cone_twist' or 'generic_6dof'; each kind uses its own transform parameters", true},
    {"body_a_rid", "integer", "Required. RID id of the first body, e.g. from create_physics_3d_body", true},
    {"body_b_rid", "integer", "Optional. RID id of the second body; the joint connects body A to the world when omitted", false},
    {"local_a", "object", "Optional. Pin joint local anchor on body A as a Vector3 object (used for type='pin')", false},
    {"local_b", "object", "Optional. Pin joint local anchor on body B as a Vector3 object (used for type='pin')", false},
    {"hinge_a", "object", "Optional. Hinge joint frame on body A as a Transform3D object (used for type='hinge')", false},
    {"hinge_b", "object", "Optional. Hinge joint frame on body B as a Transform3D object (used for type='hinge')", false},
    {"ref_a", "object", "Optional. Reference frame on body A as a Transform3D object (used for 'slider', 'cone_twist' and 'generic_6dof')", false},
    {"ref_b", "object", "Optional. Reference frame on body B as a Transform3D object (used for 'slider', 'cone_twist' and 'generic_6dof')", false},
};

const std::vector<ParamSpec> kCreatePhysics3dAreaParams = {};

const std::vector<ParamSpec> kSetPhysics3dAreaMonitorableParams = {
    {"rid", "integer", "Required. RID of the 3D physics area, e.g. from create_physics_3d_area", true},
    {"monitorable", "boolean", "Required. True lets other areas monitor this area for overlap detection; bodies are unaffected", true},
};

const std::vector<ParamSpec> kApplyPhysics3dBodyTorqueParams = {
    {"rid", "integer", "Required. RID of the 3D physics body, e.g. from create_physics_3d_body", true},
    {"torque", "object", "Required. Torque vector as a Vector3 object with x, y and z fields; each component rotates the body around that axis", true},
};

const std::vector<ParamSpec> kSetPhysics3dBodyAxisLockParams = {
    {"rid", "integer", "Required. RID of the 3D physics body, e.g. from create_physics_3d_body", true},
    {"axis", "number", "Required. Axis bit flag: 1=linear_x, 2=linear_y, 4=linear_z, 8=angular_x, 16=angular_y, 32=angular_z; only one flag per call", true},
    {"lock", "boolean", "Required. True locks the axis, false unlocks it", true},
};

const std::vector<ParamSpec> kAddPhysics3dBodyCollisionExceptionParams = {
    {"rid", "integer", "Required. RID of the 3D physics body, e.g. from create_physics_3d_body", true},
    {"excepted_body_rid", "integer", "Required. RID id of the body to exclude from collision", true},
};

const std::vector<ParamSpec> kRemovePhysics3dBodyCollisionExceptionParams = {
    {"rid", "integer", "Required. RID of the 3D physics body, e.g. from create_physics_3d_body", true},
    {"excepted_body_rid", "integer", "Required. RID id of the body to remove from the collision exception list", true},
};

const std::vector<ParamSpec> kSetPhysics3dJointParamParams = {
    {"rid", "integer", "Required. RID of the 3D joint, e.g. from create_physics_3d_joint", true},
    {"solver_priority", "integer", "Optional. Integer priority for solver order; higher values solve the joint first", false},
    {"disable_collision", "boolean", "Optional. True disables collisions between the two jointed bodies", false},
};

const std::vector<ParamSpec> kSetPhysics3dAreaSpaceParams = {
    {"rid", "integer", "Required. RID of the 3D area, e.g. from create_physics_3d_area", true},
    {"space_rid", "integer", "Required. RID of the 3D physics space to attach the area to; the area then interacts with bodies and areas in that space", true},
};

const std::vector<ParamSpec> kSetPhysics3dSpaceSolverIterationsParams = {
    {"rid", "integer", "Required. RID of the 3D physics space", true},
    {"solver_iterations", "integer", "Optional. Number of solver iterations (integer); higher values improve accuracy at higher CPU cost. Does not change gravity itself", false},
};

const std::vector<ParamSpec> kSetPhysics3dSpaceSolverParamsParams = {
    {"rid", "integer", "Required. RID of the 3D physics space", true},
    {"solver_iterations", "integer", "Optional. Number of solver iterations (integer); higher values improve constraint accuracy at higher CPU cost", false},
    {"contact_max_allowed_penetration", "number", "Optional. Maximum allowed penetration depth (number) before the solver pushes bodies apart", false},
};

const std::vector<ParamSpec> kCreatePhysics3dSoftBodyParams = {};

const std::vector<ParamSpec> kSetPhysics3dSoftBodyMeshParams = {
    {"rid", "integer", "Required. RID of the 3D soft body, e.g. from create_physics_3d_soft_body", true},
    {"mesh_rid", "integer", "Required. RID id of the mesh to assign to the soft body", true},
};

const std::vector<ParamSpec> kCreatePhysics3dSphereShapeParams = {};

const std::vector<ParamSpec> kSetPhysics3dShapeDataParams = {
    {"rid", "integer", "Required. RID of the 3D shape, e.g. from create_physics_3d_sphere_shape", true},
    {"data", "object", "Required. Shape geometry object, e.g. {'radius': 0.5} for a sphere", true},
};

const std::vector<ParamSpec> kAddPhysics3dBodyShapeParams = {
    {"rid", "integer", "Required. RID of the 3D physics body, e.g. from create_physics_3d_body", true},
    {"shape_rid", "integer", "Required. RID of the shape to attach, e.g. from create_physics_3d_sphere_shape", true},
    {"transform", "object", "Optional. Transform3D placing the shape relative to the body: object with basis (array of 3 row arrays) and origin (Vector3 object)", false},
    {"disabled", "boolean", "Optional. True adds the shape disabled so it does not collide until re-enabled; default false", false},
};

const std::vector<ParamSpec> kSetPhysics3dBodyParamParams = {
    {"rid", "integer", "Required. RID of the 3D physics body, e.g. from create_physics_3d_body", true},
    {"param", "number", "Required. Body parameter enum index: 0=bounce, 1=friction, 2=mass, 3=inertia, 4=center_of_mass, 5=gravity_scale, 6=linear_damp_mode, 7=angular_damp_mode, 8=linear_damp, 9=angular_damp", true},
    {"value", "number", "Required. Numeric value for the selected parameter, e.g. 0.5 for friction", true},
};

const std::vector<ParamSpec> kSetPhysics3dAreaParamParams = {
    {"rid", "integer", "Required. RID of the 3D physics area, e.g. from create_physics_3d_area", true},
    {"param", "number", "Required. Area parameter enum index: 0=gravity_override_mode, 1=gravity, 2=gravity_vector, 3=gravity_is_point, 4=gravity_point_unit_distance, 5=linear_damp_override_mode, 6=linear_damp, 7=angular_damp_override_mode, 8=angular_damp, 9=priority", true},
    {"value", "json", "Required. Value matching the selected parameter: a number for scalar params (e.g. gravity, damp), a Vector3 object like {'x': 0, 'y': -9.8, 'z': 0} for vectors, or a boolean", true},
};

const std::vector<ParamSpec> kSetPhysics3dSpaceParamParams = {
    {"space_rid", "integer", "Required. RID of the 3D physics space", true},
    {"param", "number", "Required. Space parameter enum index: 0=contact_recycle_radius, 1=contact_max_separation, 2=contact_max_allowed_penetration, 3=contact_default_bias, 4=body_linear_velocity_sleep_threshold, 5=body_angular_velocity_sleep_threshold, 6=body_time_to_sleep, 7=solver_iterations", true},
    {"value", "number", "Required. Numeric value for the selected parameter", true},
};

const std::vector<ParamSpec> kSetPhysics3dAreaTransformParams = {
    {"rid", "integer", "Required. RID of the 3D physics area, e.g. from create_physics_3d_area", true},
    {"transform", "object", "Required. Transform3D as an object with basis (array of 3 row arrays, each with 3 numbers) and origin (Vector3 object with x, y and z)", true},
};

const std::vector<ParamSpec> kSetPhysics3dBodyTransformParams = {
    {"rid", "integer", "Required. RID of the 3D physics body, e.g. from create_physics_3d_body", true},
    {"transform", "object", "Required. New body transform: object with basis (array of 3 row arrays) and origin (Vector3 object); sets the body's global transform directly", true},
};

const std::vector<ParamSpec> kGetPhysicsNodeRidParams = {
    {"path", "string", "Required. Node path of a CollisionObject2D or CollisionObject3D node in the edited scene, e.g. 'RigidBody3D' or 'MyBody/CharacterBody2D'; other node types fail", true},
};

const std::vector<ParamSpec> kGetDebugObjectInfoParams = {
    {"object_id", "integer", "Object instance ID (ObjectID) to resolve, as returned by scene or physics tools; looked up in ObjectDB. Returns class, name, node_path (Node) or resource_path (Resource)", true},
};

const std::vector<ParamSpec> kSetPhysicsBodyBundleParams = {
    {"dimension", "string", "Required. Physics dimension: '2d' uses PhysicsServer2D, '3d' uses PhysicsServer3D; the shape type and the node_path node type must belong to it", true},
    {"body_type", "string", "Required. Body mode name: 'static', 'kinematic', 'rigid' or 'rigid_linear'; overridden by numeric 'mode' when both are given", true},
    {"shape", "object", "Required. Shape description with 'type' plus dimensions: 2D 'circle' {radius}, 'rectangle' {size {x, y} full extents}, 'capsule' {radius, height}; 3D 'sphere' {radius}, 'box' {size {x, y, z} full extents}, 'capsule' {radius, height}", true},
    {"body_rid", "integer", "Optional. Existing body handle to reuse instead of creating one; mutually exclusive with 'node_path'", false},
    {"node_path", "string", "Optional. Scene path of a CollisionObject2D (dimension '2d') or CollisionObject3D (dimension '3d') whose server body is configured; mutually exclusive with 'body_rid'", false},
    {"layer", "integer", "Optional. Collision layer bitfield applied via body_set_collision_layer", false},
    {"mask", "integer", "Optional. Collision mask bitfield applied via body_set_collision_mask", false},
    {"mass", "number", "Optional. Body mass applied via body_set_param; must be positive", false},
    {"friction", "number", "Optional. Body friction applied via body_set_param; must be >= 0", false},
    {"bounce", "number", "Optional. Body bounce applied via body_set_param; must be >= 0", false},
    {"mode", "number", "Optional. Numeric BodyMode 0=static, 1=kinematic, 2=rigid, 3=rigid_linear; overrides 'body_type' when given", false},
};

const std::vector<ParamSpec> kCreateCollisionShapeParams = {
    {"dim", "string", "Required. Physics dimension: '2d' creates a Shape2D resource for CollisionShape2D, '3d' creates a Shape3D resource for CollisionShape3D; the shape type must belong to it", true},
    {"shape", "string", "Required. Shape type name: 2D 'circle', 'rectangle' or 'capsule'; 3D 'sphere', 'box' or 'capsule'; must belong to dim", true},
    {"params", "object", "Required. Shape dimensions object: circle/sphere {radius}, rectangle {size {x, y} full extents}, box {size {x, y, z} full extents}, capsule {radius, height}; every number must be > 0. RectangleShape2D and BoxShape3D sizes are full extents and need no halving, unlike PhysicsServer2D rectangle shapes which take half extents", true},
};

const std::vector<ParamSpec> kAssignCollisionShapeParams = {
    {"node_path", "string", "Required. Scene path of a CollisionShape2D or CollisionShape3D node in the edited scene; other node types fail with the actual class", true},
    {"shape_ref", "object", "Required. Shape resource reference: an object_id integer from create_collision_shape, a res:// or memory:// string, or {\"path\": \"res://...\"} / {\"resource\": \"memory://...\"} / {\"object_id\": ...} / {\"object_id_str\": ...} / {\"name\": ...}; memory:// resources are rejected, save them first with save_resource and pass the res:// path. Must be a Shape2D for CollisionShape2D and a Shape3D for CollisionShape3D, otherwise the actual class is reported", true},
};

const std::vector<std::string> kPhysicsQueryModes = {
    "intersect_point", "intersect_ray", "intersect_shape", "cast_motion",
    "collide_shape",   "rest_info",     "test_motion",     "contacts",
    "area_overlaps"};

inline godot_autopilot::util::JsonValue physics_query_schema() {
  godot_autopilot::util::JsonValue schema_value = schema::build_schema(kPhysicsQueryParams);
  godot_autopilot::util::JsonValue *properties = schema_value.Find("properties");
  if (properties != nullptr && properties->IsObject()) {
    godot_autopilot::util::JsonValue mode(godot_autopilot::util::JsonValue::object_tag);
    mode["type"] = godot_autopilot::util::JsonValue("string");
    mode["description"] = godot_autopilot::util::JsonValue(
        "Query mode: intersect_point|intersect_ray|intersect_shape|cast_motion|"
        "collide_shape|rest_info|test_motion|contacts|area_overlaps");
    godot_autopilot::util::JsonValue values(godot_autopilot::util::JsonValue::array_tag);
    for (const std::string &value : kPhysicsQueryModes)
      values.PushBack(godot_autopilot::util::JsonValue(value));
    mode["enum"] = std::move(values);
    (*properties)["mode"] = std::move(mode);
  }
  return schema_value;
}

inline godot_autopilot::util::JsonValue physics_query_alias_args(const godot_autopilot::util::JsonValue &args,
                                               int dimension,
                                               const char *mode) {
  godot_autopilot::util::JsonValue out(godot_autopilot::util::JsonValue::object_tag);
  if (args.IsObject())
    out = args;
  out["dimension"] = godot_autopilot::util::JsonValue(dimension);
  out["mode"] = godot_autopilot::util::JsonValue(mode);
  return out;
}

inline godot_autopilot::util::JsonValue physics_query_legacy_project(godot_autopilot::util::JsonValue result) {
  if (!result.IsObject())
    return result;
  result.GetObject().erase("dimension");
  result.GetObject().erase("mode");
  return result;
}

inline ToolAlias physics_query_alias(const char *name, int dimension,
                                     const char *mode) {
  ToolAlias alias;
  alias.name = name;
  alias.canonical = "physics_query";
  alias.adapt_args = [dimension, mode](const godot_autopilot::util::JsonValue &args) {
    return physics_query_alias_args(args, dimension, mode);
  };
  alias.project_result = physics_query_legacy_project;
  alias.deprecated_since = tool_lifecycle::kDeprecatedSince;
  alias.removal_version = tool_lifecycle::kRemovalVersion;
  return alias;
}

} // namespace

inline std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> make_tools() {
  std::vector<std::unique_ptr<::godot_autopilot::ToolBase>> v;
  v.reserve(46);
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("get_physics_2d_space_direct_state")
      .desc("Get the direct state of a 2D physics space, the gateway for physics intersection queries. Pass the space RID and use this before the intersect_physics_2d_* tools to confirm the space is active and attached to a scene. Returns the space RID, a valid flag and the available queries (intersect_ray, intersect_point, intersect_shape, cast_motion, collide_shape, get_rest_info). Fails when the space is inactive or not in a scene")
      .category("Physics")
      .tags({"physics", "2d", "space"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kGetPhysics2dSpaceDirectStateParams)
      .handler(physics_ops::handle_2d_space_get_direct_state)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("physics_query")
      .desc("Run one physics query against PhysicsServer2D (dimension=2) or PhysicsServer3D (dimension=3). Required mode selects the query: intersect_point|intersect_ray|intersect_shape|cast_motion|collide_shape|rest_info|test_motion|contacts|area_overlaps. Space queries need space_rid, except dimension 2 intersect_ray which may omit it to auto-detect the edited scene viewport's World2D space; shape queries need shape_rid; intersect_point needs position; intersect_ray needs from and to; test_motion needs body_rid, from and motion; contacts needs body_rid; area_overlaps needs area_rid or node_path of an Area2D/Area3D node. Vectors use {x, y} for dimension 2 and {x, y, z} for dimension 3; test_motion from uses Transform2D {origin, rotation, scale} or Transform3D {basis, origin}. Returns result plus mode and dimension: result is the hit or null for intersect_ray, an array of hits for intersect_point and intersect_shape, {safe, unsafe} proportions for cast_motion, {points} contact-point pairs for collide_shape, the rest-info dictionary or null for rest_info, {safe, unsafe, travel, remainder, collision, collisions} for test_motion, {count, contacts} for contacts, and {bodies, areas} for area_overlaps")
      .category("Physics")
      .tags({"physics", "query", "2d", "3d", "intersect", "point", "ray",
                  "shape", "cast_motion", "collide_shape", "rest_info",
                  "test_motion", "contacts", "area_overlaps",
                  "intersect_physics_2d_ray", "intersect_physics_2d_shape",
                  "intersect_physics_2d_point", "intersect_physics_3d_ray",
                  "intersect_physics_3d_shape", "intersect_physics_3d_point"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kPhysicsQueryParams)
      .handler(physics_ops::handle_physics_query)
      .raw_schema(physics_query_schema())
      .aliases({
          physics_query_alias("intersect_physics_2d_point", 2,
                              "intersect_point"),
          physics_query_alias("intersect_physics_2d_ray", 2, "intersect_ray"),
          physics_query_alias("intersect_physics_2d_shape", 2,
                              "intersect_shape"),
          physics_query_alias("intersect_physics_3d_point", 3,
                              "intersect_point"),
          physics_query_alias("intersect_physics_3d_ray", 3, "intersect_ray"),
          physics_query_alias("intersect_physics_3d_shape", 3,
                              "intersect_shape"),
      })
      .examples({"{\"dimension\":3,\"mode\":\"intersect_ray\",\"space_rid\":7,\"from\":{\"x\":0,\"y\":1,\"z\":0},\"to\":{\"x\":0,\"y\":-1,\"z\":0}}",
       "{\"dimension\":3,\"mode\":\"cast_motion\",\"space_rid\":7,\"shape_rid\":9,\"transform\":{\"origin\":{\"x\":0,\"y\":1,\"z\":0}},\"motion\":{\"x\":0,\"y\":-2,\"z\":0}}",
       "{\"dimension\":3,\"mode\":\"test_motion\",\"body_rid\":11,\"from\":{\"origin\":{\"x\":0,\"y\":1,\"z\":0}},\"motion\":{\"x\":0,\"y\":-2,\"z\":0}}",
       "{\"dimension\":2,\"mode\":\"contacts\",\"body_rid\":5}",
       "{\"dimension\":3,\"mode\":\"area_overlaps\",\"node_path\":\"Area3D\"}"})
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_physics_2d_body")
      .desc("Create a 2D physics body in the physics server and return its RID handle. Pass the returned RID to set_physics_2d_body_mode, apply_physics_2d_body_force, apply_physics_2d_body_impulse, set_physics_2d_body_state and get_physics_2d_body_state. The body is a server-side object with no scene node, so it is driven only through these tools and nothing appears in the editor scene tree. Returns an object with the numeric RID id and an is_valid flag")
      .category("Physics")
      .tags({"physics", "2d", "body", "create"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kCreatePhysics2dBodyParams)
      .handler(physics_ops::handle_2d_body_create)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_2d_body_mode")
      .desc("Set the simulation mode of a 2D physics body created by create_physics_2d_body. Requires rid and mode: 0=static, 1=kinematic, 2=rigid, 3=rigid_linear. Only rigid modes respond to forces and impulses from the apply_physics_2d_body_* tools. Returns 'ok' or an error for invalid RIDs and out-of-range modes")
      .category("Physics")
      .tags({"physics", "2d", "body", "mode"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics2dBodyModeParams)
      .handler(physics_ops::handle_2d_body_set_mode)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("apply_physics_2d_body_force")
      .desc("Apply a continuous force to a 2D physics body, accelerating it while the force is applied. Requires rid and force (Vector2 with x and y); optional position offsets the force to a specific point, while omitting it applies a central force through the center of mass. Only affects bodies in rigid modes. Returns 'ok' or an error when the body RID or force is missing")
      .category("Physics")
      .tags({"physics", "2d", "body", "force"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kApplyPhysics2dBodyForceParams)
      .handler(physics_ops::handle_2d_body_apply_force)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("apply_physics_2d_body_impulse")
      .desc("Apply an instantaneous impulse to a 2D physics body, causing an immediate change in velocity. Requires rid and impulse (Vector2 with x and y); optional position applies the impulse off-center, which adds rotation, while omitting it applies a central impulse. Use this for single quick events such as jumps or hits instead of apply_physics_2d_body_force. Returns 'ok' or an error for missing parameters")
      .category("Physics")
      .tags({"physics", "2d", "body", "impulse"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kApplyPhysics2dBodyImpulseParams)
      .handler(physics_ops::handle_2d_body_apply_impulse)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_2d_body_state")
      .desc("Set a state field on a 2D physics body, such as its transform or velocity. Requires rid, state and value; state selects the field: 0=transform, 1=linear_vel, 2=angular_vel, 3=sleeping, 4=can_sleep, and value must match (transform object, Vector2 or boolean). Pair with get_physics_2d_body_state to read the same fields. Returns 'ok' or an error for invalid state values")
      .category("Physics")
      .tags({"physics", "2d", "body", "state"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics2dBodyStateParams)
      .handler(physics_ops::handle_2d_body_set_state)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("get_physics_2d_body_state")
      .desc("Read a state field from a 2D physics body, the counterpart of set_physics_2d_body_state. Requires rid and state, where state is 0=transform, 1=linear_vel, 2=angular_vel, 3=sleeping or 4=can_sleep. Returns the field value serialized as JSON, such as a transform object, a Vector2 or a boolean. Use this to track body movement during server-side simulations")
      .category("Physics")
      .tags({"physics", "2d", "body", "state"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kGetPhysics2dBodyStateParams)
      .handler(physics_ops::handle_2d_body_get_state)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_physics_2d_joint")
      .desc("Create a 2D physics joint linking two bodies and return its RID handle. Requires type: pin, groove or damped_spring; pin needs anchor and optionally body_a/body_b, groove needs groove1_a, groove2_a and anchor_b, damped_spring needs anchor_a, anchor_b and body_a. Bodies are the RIDs from create_physics_2d_body. Returns the joint RID, or an error when required per-type parameters are missing")
      .category("Physics")
      .tags({"physics", "2d", "joint", "create"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kCreatePhysics2dJointParams)
      .handler(physics_ops::handle_2d_joint_create)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_physics_2d_area")
      .desc("Create a 2D physics area and return its RID handle. Areas detect overlaps and can apply effects such as gravity over their volume, unlike bodies which collide; use set_physics_2d_area_monitorable to control whether other areas can monitor it. Returns an object with the numeric RID id and an is_valid flag")
      .category("Physics")
      .tags({"physics", "2d", "area", "create"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kCreatePhysics2dAreaParams)
      .handler(physics_ops::handle_2d_area_create)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_2d_area_monitorable")
      .desc("Set whether a 2D physics area can be monitored by other areas, controlling overlap detection between areas. Requires rid and monitorable; with monitorable false, other areas will not receive overlap events involving this area, while bodies are unaffected. Returns 'ok' or an error for invalid RIDs")
      .category("Physics")
      .tags({"physics", "2d", "area", "monitorable"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics2dAreaMonitorableParams)
      .handler(physics_ops::handle_2d_area_set_monitorable)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_physics_2d_circle_shape")
      .desc("Create a 2D circle shape in PhysicsServer2D and return its RID handle. The RID cannot be assigned directly to CollisionShape2D.shape, which expects a Shape2D resource; to bridge it to a node, create a .tres via save_resource(class_type='CircleShape2D') and set CollisionShape2D.shape with set_property using type_hint='Resource'. The RID is only usable with physics server queries such as set_physics_2d_shape_data and intersect_physics_2d_shape")
      .category("Physics")
      .tags({"physics", "2d", "shape"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kCreatePhysics2dCircleShapeParams)
      .handler(physics_ops::handle_2d_shape_create)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_2d_shape_data")
      .desc("Set the geometric data of a 2D circle shape RID, configuring its size for physics queries. Requires rid and data, where data is an object such as {'radius': 10} for a circle. Use after create_physics_2d_circle_shape and before intersect_physics_2d_shape so the query uses the correct dimensions. Returns 'ok' or an error for missing parameters")
      .category("Physics")
      .tags({"physics", "2d", "shape"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics2dShapeDataParams)
      .handler(physics_ops::handle_2d_shape_set_data)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("get_physics_3d_space_direct_state")
      .desc("Get the direct state of a 3D physics space, the gateway for 3D physics intersection queries. Pass the space RID and use this before the intersect_physics_3d_* tools to confirm the space is active and attached to a scene, since 3D queries fail on inactive spaces. Returns the space RID, a valid flag and the available queries (intersect_ray, intersect_point, intersect_shape, cast_motion, collide_shape, get_rest_info)")
      .category("Physics")
      .tags({"physics", "3d", "space"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kGetPhysics3dSpaceDirectStateParams)
      .handler(physics_ops::handle_3d_space_get_direct_state)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_physics_3d_body")
      .desc("Create a 3D physics body in the physics server and return its RID handle. Pass the returned RID to set_physics_3d_body_mode, set_physics_3d_body_transform, apply_physics_3d_body_force, apply_physics_3d_body_impulse, apply_physics_3d_body_torque and set_physics_3d_body_state. The body is a server-side object with no scene node, driven only through these tools. Returns an object with the numeric RID id and an is_valid flag")
      .category("Physics")
      .tags({"physics", "3d", "body", "create"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kCreatePhysics3dBodyParams)
      .handler(physics_ops::handle_3d_body_create)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_body_mode")
      .desc("Set the simulation mode of a 3D physics body created by create_physics_3d_body. Requires rid and mode: 0=static, 1=kinematic, 2=rigid, 3=rigid_linear. Only rigid modes respond to forces, impulses and torque from the apply_physics_3d_body_* tools. Returns 'ok' or an error for invalid RIDs and out-of-range modes")
      .category("Physics")
      .tags({"physics", "3d", "body", "mode"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dBodyModeParams)
      .handler(physics_ops::handle_3d_body_set_mode)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("apply_physics_3d_body_force")
      .desc("Apply a continuous force to a 3D physics body, accelerating it while the force is applied. Requires rid and force (Vector3 with x, y and z); optional position offsets the force to a specific point, while omitting it applies a central force through the center of mass. Only affects bodies in rigid modes. Returns 'ok' or an error when the body RID or force is missing")
      .category("Physics")
      .tags({"physics", "3d", "body", "force"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kApplyPhysics3dBodyForceParams)
      .handler(physics_ops::handle_3d_body_apply_force)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("apply_physics_3d_body_impulse")
      .desc("Apply an instantaneous impulse to a 3D physics body, causing an immediate change in velocity. Requires rid and impulse (Vector3 with x, y and z); optional position applies the impulse off-center, adding rotation, while omitting it applies a central impulse. Use this for single quick events such as jumps or hits instead of apply_physics_3d_body_force. Returns 'ok' or an error for missing parameters")
      .category("Physics")
      .tags({"physics", "3d", "body", "impulse"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kApplyPhysics3dBodyImpulseParams)
      .handler(physics_ops::handle_3d_body_apply_impulse)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_body_state")
      .desc("Set a state field on a 3D physics body, such as its transform or velocity. Requires rid, state and value; state selects the field: 0=transform, 1=linear_vel, 2=angular_vel, 3=sleeping, 4=can_sleep, and value must match (transform object, Vector3 or boolean). Pair with get_physics_3d_body_state to read the same fields. Returns 'ok' or an error for invalid state values")
      .category("Physics")
      .tags({"physics", "3d", "body", "state"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dBodyStateParams)
      .handler(physics_ops::handle_3d_body_set_state)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("get_physics_3d_body_state")
      .desc("Read a state field from a 3D physics body, the counterpart of set_physics_3d_body_state. Requires rid and state, where state is 0=transform, 1=linear_vel, 2=angular_vel, 3=sleeping or 4=can_sleep. Returns the field value serialized as JSON, such as a transform object, a Vector3 or a boolean. Use this to track body movement during server-side simulations")
      .category("Physics")
      .tags({"physics", "3d", "body", "state"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kGetPhysics3dBodyStateParams)
      .handler(physics_ops::handle_3d_body_get_state)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_physics_3d_joint")
      .desc("Create a 3D physics joint linking two bodies and return its RID handle. Requires type: pin, hinge, slider, cone_twist or generic_6dof, and body_a_rid from create_physics_3d_body; body_b_rid and the joint-specific transforms are optional. Pin takes local_a/local_b, hinge takes hinge_a/hinge_b, and the remaining types take ref_a/ref_b. Returns the joint RID, or an error when required parameters are missing")
      .category("Physics")
      .tags({"physics", "3d", "joint", "create"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kCreatePhysics3dJointParams)
      .handler(physics_ops::handle_3d_joint_create)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_physics_3d_area")
      .desc("Create a 3D physics area and return its RID handle. Areas detect overlaps and can apply effects such as gravity and damping over their volume, unlike bodies which collide; use set_physics_3d_area_param, set_physics_3d_area_transform and set_physics_3d_area_space to configure it. Returns an object with the numeric RID id and an is_valid flag")
      .category("Physics")
      .tags({"physics", "3d", "area", "create"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kCreatePhysics3dAreaParams)
      .handler(physics_ops::handle_3d_area_create)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_area_monitorable")
      .desc("Set whether a 3D physics area can be monitored by other areas, controlling overlap detection between areas. Requires rid and monitorable; with monitorable false, other areas will not receive overlap events involving this area, while bodies are unaffected. Returns 'ok' or an error for invalid RIDs")
      .category("Physics")
      .tags({"physics", "3d", "area", "monitorable"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dAreaMonitorableParams)
      .handler(physics_ops::handle_3d_area_set_monitorable)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("apply_physics_3d_body_torque")
      .desc("Apply a rotational torque to a 3D physics body, spinning it around the given axis. Requires rid and torque (Vector3 with x, y and z), where each component sets rotation around that axis. Only affects bodies in rigid modes; there is no 2D counterpart because 2D rotation is scalar. Returns 'ok' or an error for missing parameters")
      .category("Physics")
      .tags({"physics", "3d", "body", "torque"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kApplyPhysics3dBodyTorqueParams)
      .handler(physics_ops::handle_3d_body_apply_torque)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_body_axis_lock")
      .desc("Lock or unlock a single movement axis on a 3D physics body, restricting its freedom of motion. Requires rid, axis and lock; axis is a bit flag: 1=linear_x, 2=linear_y, 4=linear_z, 8=angular_x, 16=angular_y, 32=angular_z, and lock is true to lock or false to unlock. Works on bodies created by create_physics_3d_body. Returns 'ok' or an error for invalid axis values")
      .category("Physics")
      .tags({"physics", "3d", "body", "axis_lock"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dBodyAxisLockParams)
      .handler(physics_ops::handle_3d_body_set_axis_lock)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("add_physics_3d_body_collision_exception")
      .desc("Add a collision exception to a 3D physics body so it stops colliding with another body. Requires rid and excepted_body_rid, both RIDs from create_physics_3d_body. The exception persists until removed with remove_physics_3d_body_collision_exception. Returns 'ok' or an error when either RID is invalid")
      .category("Physics")
      .tags({"physics", "3d", "collision", "exception"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kAddPhysics3dBodyCollisionExceptionParams)
      .handler(physics_ops::handle_3d_body_add_collision_exception)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("remove_physics_3d_body_collision_exception")
      .desc("Remove a collision exception from a 3D physics body, re-enabling collisions with the previously excepted body. Requires rid and excepted_body_rid, matching the pair set with add_physics_3d_body_collision_exception. Collisions are only re-enabled after this call, so pairing the two tools keeps the exception list accurate. Returns 'ok' or an error when either RID is invalid")
      .category("Physics")
      .tags({"physics", "3d", "collision", "exception"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kRemovePhysics3dBodyCollisionExceptionParams)
      .handler(physics_ops::handle_3d_body_remove_collision_exception)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_joint_param")
      .desc("Set a parameter on a 3D physics joint created by create_physics_3d_joint. Requires rid and at least one of solver_priority (integer, higher values solve the joint first) or disable_collision (boolean, stops the two jointed bodies from colliding); both are optional, and only the ones supplied are applied. Returns 'ok' or an error for invalid RIDs")
      .category("Physics")
      .tags({"physics", "3d", "joint", "param"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dJointParamParams)
      .handler(physics_ops::handle_3d_joint_set_param)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_area_space")
      .desc("Attach a 3D area to a physics space (area_set_space semantics). Requires rid of the area and space_rid of the target space; the area then interacts with bodies and other areas in that space. Use this to move an area between spaces or to attach one created by create_physics_3d_area to a specific space. Returns 'ok' or an error when either RID is invalid")
      .category("Physics")
      .tags({"physics", "3d", "area", "space_override"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dAreaSpaceParams)
      .handler(physics_ops::handle_3d_area_set_space_override)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_space_solver_iterations")
      .desc("Set the solver iterations of a 3D physics space, trading simulation accuracy for performance. Requires rid; higher solver_iterations values improve constraint accuracy but cost more CPU. This does not change gravity itself: actual gravity is configured through set_physics_3d_area_param or the project's physics settings. Returns 'ok' or an error for invalid RIDs")
      .category("Physics")
      .tags({"physics", "3d", "space", "gravity"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dSpaceSolverIterationsParams)
      .handler(physics_ops::handle_3d_space_set_gravity)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_space_solver_params")
      .desc("Set solver parameters on a 3D physics space: solver_iterations and contact_max_allowed_penetration. Requires rid; solver_iterations (integer) controls constraint accuracy, while contact_max_allowed_penetration (number) sets how deep bodies may overlap before the solver corrects them. Both are optional and applied only when supplied. Returns 'ok' or an error for invalid RIDs")
      .category("Physics")
      .tags({"physics", "3d", "space", "debug"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dSpaceSolverParamsParams)
      .handler(physics_ops::handle_3d_space_set_debug)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_physics_3d_soft_body")
      .desc("Create a 3D soft body and return its RID handle. Soft bodies deform under physics forces instead of moving rigidly; assign a mesh with set_physics_3d_soft_body_mesh to give it shape. Returns an object with the numeric RID id and an is_valid flag")
      .category("Physics")
      .tags({"physics", "3d", "soft_body", "create"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kCreatePhysics3dSoftBodyParams)
      .handler(physics_ops::handle_3d_soft_body_create)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_soft_body_mesh")
      .desc("Set the mesh of a 3D soft body, defining the surface that deforms under physics forces. Requires rid of the soft body from create_physics_3d_soft_body and mesh_rid of the mesh to assign. The mesh must be created or loaded before calling this. Returns 'ok' or an error when either RID is invalid")
      .category("Physics")
      .tags({"physics", "3d", "soft_body", "mesh"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dSoftBodyMeshParams)
      .handler(physics_ops::handle_3d_soft_body_set_mesh)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_physics_3d_sphere_shape")
      .desc("Create a sphere shape in the physics server and return its RID handle. The RID cannot be assigned directly to CollisionShape3D.shape, which expects a SphereShape3D resource; to bridge it to a node, create a .tres via save_resource(class_type='SphereShape3D') and assign it with set_property using type_hint='Resource'. The RID is only usable with physics server queries such as set_physics_3d_shape_data, add_physics_3d_body_shape and intersect_physics_3d_shape")
      .category("Physics")
      .tags({"physics", "3d", "shape"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kCreatePhysics3dSphereShapeParams)
      .handler(physics_ops::handle_3d_shape_create)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_shape_data")
      .desc("Set the geometric data of a sphere shape RID, configuring its size for physics queries. Requires rid and data, where data is an object such as {'radius': 0.5} for a sphere. Use after create_physics_3d_sphere_shape and before queries such as intersect_physics_3d_shape so the shape has the correct dimensions. Returns 'ok' or an error for missing parameters")
      .category("Physics")
      .tags({"physics", "3d", "shape"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dShapeDataParams)
      .handler(physics_ops::handle_3d_shape_set_data)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("add_physics_3d_body_shape")
      .desc("Add a shape RID to a 3D physics body, giving it collision geometry. Requires rid of the body from create_physics_3d_body and shape_rid from create_physics_3d_sphere_shape; optional transform places the shape relative to the body, disabled starts it disabled (default false). Returns 'ok' or an error when either RID is invalid")
      .category("Physics")
      .tags({"physics", "3d", "body"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kAddPhysics3dBodyShapeParams)
      .handler(physics_ops::handle_3d_body_add_shape)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_body_param")
      .desc("Set a physics parameter on a 3D body by enum index, such as mass, friction or gravity scale. Requires rid, param and value; param is a number matching the engine's BodyParameter enum (0=bounce, 1=friction, 2=mass, 3=inertia, 4=center_of_mass, 5=gravity_scale, 6=linear_damp_mode, 7=angular_damp_mode, 8=linear_damp, 9=angular_damp), and value is the numeric setting. Returns 'ok' or an error for invalid RIDs")
      .category("Physics")
      .tags({"physics", "3d", "body"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dBodyParamParams)
      .handler(physics_ops::handle_3d_body_set_param)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_area_param")
      .desc("Set a physics parameter on a 3D area by enum index, such as gravity, damping or priority. Requires rid, param and value; param is a number matching the engine's AreaParameter enum (0=gravity_override_mode, 1=gravity, 2=gravity_vector, 3=gravity_is_point, 4=gravity_point_unit_distance, 5=linear_damp_override_mode, 6=linear_damp, 7=angular_damp_override_mode, 8=angular_damp, 9=priority), and value matches the parameter's type (number, Vector3 object or boolean). Returns 'ok' or an error for invalid RIDs")
      .category("Physics")
      .tags({"physics", "3d", "area"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dAreaParamParams)
      .handler(physics_ops::handle_3d_area_set_param)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_space_param")
      .desc("Set a physics parameter on a 3D space by enum index, such as solver iterations or penetration limits. Requires space_rid, param and value; param is a number matching the engine's SpaceParameter enum (0=contact_recycle_radius, 1=contact_max_separation, 2=contact_max_allowed_penetration, 3=contact_default_bias, 4=body_linear_velocity_sleep_threshold, 5=body_angular_velocity_sleep_threshold, 6=body_time_to_sleep, 7=solver_iterations), and value is the numeric setting. Returns 'ok' or an error for invalid RIDs")
      .category("Physics")
      .tags({"physics", "3d", "space"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dSpaceParamParams)
      .handler(physics_ops::handle_3d_space_set_param)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_area_transform")
      .desc("Set the global transform of a 3D physics area, placing its detection volume in the space. Requires rid and transform (Transform3D with basis array and origin). Use this after create_physics_3d_area to position the area where it should detect overlaps. Returns 'ok' or an error when the transform is missing")
      .category("Physics")
      .tags({"physics", "3d", "area"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dAreaTransformParams)
      .handler(physics_ops::handle_3d_area_set_transform)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_3d_body_transform")
      .desc("Set the global transform of a 3D physics body, teleporting it in the space. Requires rid and transform (Transform3D with basis array and origin). Use this on bodies created by create_physics_3d_body to place them before simulation or to snap them to a new pose. Returns 'ok' or an error when the transform is missing")
      .category("Physics")
      .tags({"physics", "3d", "body"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kSetPhysics3dBodyTransformParams)
      .handler(physics_ops::handle_3d_body_set_transform)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("get_physics_node_rid")
      .desc("Get the RID of a physics node, bridging scene nodes to the server-side physics tools. Requires path to a CollisionObject2D or CollisionObject3D node (such as a RigidBody2D or CharacterBody3D) inside the edited scene; other node types fail. Returns the numeric RID id and an is_valid flag, which you can then pass as rid to the create_physics_3d_body family of tools")
      .category("Physics")
      .tags({"physics", "rid", "bridge"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kGetPhysicsNodeRidParams)
      .handler(physics_ops::handle_physics_node_get_rid)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("get_debug_object_info")
      .desc("Resolve an object instance ID (ObjectID) to its class and identity. Use it with object IDs obtained from scene or physics tools to identify what an object is. Returns result 'ok', class (Godot class name), name and node_path (for Nodes), plus resource_path (for Resources); errors out if the ID is stale or invalid.")
      .category("Debug")
      .tags({"utility", "debug", "physics"})
      .side_effect(SideEffect::None)
      .flags(tool_flags::kNone)
      .params(kGetDebugObjectInfoParams)
      .handler(physics_ops::handle_resolve_object)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("set_physics_body_bundle")
      .desc("Create a physics body together with its collision shape and parameters in one call: creates (or reuses) the body, creates the shape, attaches it with body_add_shape and applies mode, layer, mask, mass, friction and bounce. Required 'dimension' is '2d' (PhysicsServer2D) or '3d' (PhysicsServer3D); required 'body_type' is 'static', 'kinematic', 'rigid' or 'rigid_linear' (optional numeric 'mode' 0-3 overrides it). Required 'shape' carries 'type' plus dimensions: 2D 'circle' with radius, 'rectangle' with full-extent size {x, y}, 'capsule' with radius and height; 3D 'sphere' with radius, 'box' with full-extent size {x, y, z}, 'capsule' with radius and height; the type must belong to the requested dimension. Omit both 'body_rid' and 'node_path' to create a new server body, pass 'body_rid' to reuse an existing body handle, or pass 'node_path' to configure the server body of a CollisionObject2D (2d) or CollisionObject3D (3d) in the edited scene; 'body_rid' and 'node_path' are mutually exclusive. The returned body_rid and shape_rid are physics-server handles: a shape RID cannot be assigned directly to CollisionShape2D.shape or CollisionShape3D.shape, which expect Shape2D/Shape3D resources, so bridge through save_resource plus set_property instead, and use the RIDs with the intersect_physics_* and set_physics_* server tools. Returns 'body_rid', 'shape_rid' and 'params_applied'.")
      .category("Physics")
      .tags({"physics", "body", "bundle"})
      .side_effect(SideEffect::WritesFile)
      .flags(tool_flags::kSceneTarget)
      .params(kSetPhysicsBodyBundleParams)
      .handler(physics_ops::handle_body_bundle)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("create_collision_shape")
      .desc("Create a Shape2D or Shape3D resource in memory for a CollisionShape node. Required 'dim' is '2d' (Shape2D for CollisionShape2D) or '3d' (Shape3D for CollisionShape3D); required 'shape' is the type name: 2D 'circle', 'rectangle' or 'capsule', 3D 'sphere', 'box' or 'capsule', and must belong to dim. Required 'params' carries the dimensions: circle/sphere {radius}, rectangle {size {x, y} full extents}, box {size {x, y, z} full extents}, capsule {radius, height}, every number > 0. RectangleShape2D and BoxShape3D sizes are full extents and need no halving, unlike PhysicsServer2D rectangle shapes which take half extents; capsule radius/height map directly to CapsuleShape2D/CapsuleShape3D properties, unlike the server Array/Dictionary shape_set_data forms. The resource is pathless and registered for lookup via the returned object_id, so it can be passed to assign_collision_shape; memory:// resources from create_resource cannot be assigned to nodes. Returns class, object_id, object_id_str, path, dim and shape.")
      .category("Physics")
      .tags({"physics", "shape", "create"})
      .side_effect(SideEffect::WritesFile)
      .flags(tool_flags::kSceneTarget)
      .params(kCreateCollisionShapeParams)
      .handler(physics_ops::handle_collision_shape_create)
      .build()));
  v.push_back(make_spec_tool(ToolSpec::builder()
      .name("assign_collision_shape")
      .desc("Assign a Shape resource to a CollisionShape node in the edited scene. Required 'node_path' is a CollisionShape2D or CollisionShape3D node; other node types fail with the actual class. Required 'shape_ref' is the shape to assign: an object_id integer from create_collision_shape, a res:// or memory:// string, or {\"path\": \"res://...\"} / {\"resource\": \"memory://...\"} / {\"object_id\": ...} / {\"object_id_str\": ...} / {\"name\": ...}. Memory:// resources are rejected because they are not persistent: save them first with save_resource to a res:// path and pass that path instead. The resource must match the node dimension: Shape2D for CollisionShape2D and Shape3D for CollisionShape3D, otherwise the actual class is reported. Only the in-memory scene changes, call save_editor_scene afterwards to persist. Returns ok with assigned, node_path, shape_class, object_id and undo info.")
      .category("Physics")
      .tags({"physics", "shape", "assign"})
      .side_effect(SideEffect::WritesScene)
      .flags(tool_flags::kSceneTarget)
      .params(kAssignCollisionShapeParams)
      .handler(physics_ops::handle_collision_shape_assign)
      .build()));
  return v;
}

} // namespace physics_tools
} // namespace godot_autopilot

#endif