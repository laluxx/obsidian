/// physics_api.c — Mesh-scoped Jolt operations through stable Monad handles
#include "physics_api.h"
#include "foreign.h"
#include "physics.h"
#include "scene.h"
#include "shatter.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define MESH_REF "obsidian.mesh"
#define PHYSICS_BODY_REF "obsidian.physics-body"

static bool read_vector(monad_value_t *const *args, float value[3],
                        monad_error_t *error);

static ObsIdentityView physics_mesh_view(void) {
  return (ObsIdentityView){
      .items = scene->meshes.items,
      .stride = sizeof(Mesh),
      .count = scene->meshes.count,
      .identity_offset = offsetof(Mesh, foreign_identity),
      .revision = scene->mesh_revision,
      .kind = OBS_ID_MESH,
  };
}

static bool physics_mesh_value(monad_value_t *value, ObsMonadRuntime *host,
                               Mesh **mesh, monad_error_t *error) {
  size_t index = 0;
  if (!obs_host_owner(host) || !scene ||
      scene->meshes.count > scene->meshes.capacity ||
      !obs_host_resolve_identity(value, host, MESH_REF, &scene->foreign_objects,
                                 physics_mesh_view(), &index, error))
    return false;
  if (mesh)
    *mesh = &scene->meshes.items[index];
  return true;
}

static bool physics_write_allowed(monad_error_t *error) {
  if (obs_monad_effect_allowed(OBS_EFFECT_WRITE, OBS_LIFETIME_ENGINE, false))
    return true;
  obs_host_invalid(error, "physics writes are forbidden during publication");
  return false;
}

static bool physics_body_value(monad_value_t *value, ObsMonadRuntime *host,
                               void **body, monad_error_t *error) {
  void *candidate = NULL;
  if (!obs_host_ref_value(value, host, PHYSICS_BODY_REF,
                          obs_host_epoch(host, physics_body_epoch()),
                          &candidate, error))
    return false;
  float position[3];
  if (!physics_body_get_position(candidate, position))
    return obs_host_invalid(error, "physics body reference is no longer live"),
           false;
  if (body)
    *body = candidate;
  return true;
}

static monad_status_t physics_body_create_host(monad_object_space_t *space,
                                               size_t argc,
                                               monad_value_t *const *args,
                                               monad_value_t **out, void *ctx,
                                               monad_error_t *error) {
  int64_t shape = 0;
  double values[9];
  float position[3], dimensions[3];
  if (!physics_write_allowed(error) || argc != 10 || !args || !out ||
      !obs_host_owner(ctx) ||
      monad_value_as_i64(args[0], &shape, error) != MONAD_OK ||
      (shape != 1 && shape != 2))
    return obs_host_invalid(
        error, "physics-body-create!: shape 1 (sphere) or 2 (box), position "
               "XYZ, dimensions XYZ, mass, friction, restitution");
  for (size_t i = 0; i < 9; ++i)
    if (monad_value_as_f64(args[i + 1], &values[i], error) != MONAD_OK ||
        !isfinite(values[i]) || fabs(values[i]) > 1.0e9)
      return obs_host_invalid(error,
                              "physics-body-create!: all dimensions, position "
                              "and coefficients must be finite and bounded");
  for (int i = 0; i < 3; ++i) {
    position[i] = (float)values[i];
    dimensions[i] = (float)values[i + 3];
  }
  if (values[6] < 0.0 || values[6] > 1.0e9 || values[7] < 0.0 ||
      values[7] > 1.0 || values[8] < 0.0 || values[8] > 1.0)
    return obs_host_invalid(
        error,
        "physics-body-create!: mass >= 0; friction and restitution in [0,1]");
  void *body =
      physics_body_create((int)shape, position, dimensions, (float)values[6],
                          (float)values[7], (float)values[8]);
  if (!body)
    return obs_host_invalid(error, "Jolt could not create the requested body");
  if (!obs_host_borrow(space, ctx, PHYSICS_BODY_REF, body,
                       obs_host_epoch(ctx, physics_body_epoch()), out, error)) {
    (void)physics_body_destroy(body);
    return error ? error->status : MONAD_ERROR_INVALID_ARGUMENT;
  }
  return MONAD_OK;
}

static monad_status_t physics_options_body_create_host(
    monad_object_space_t *space, size_t argc, monad_value_t *const *args,
    monad_value_t **out, void *ctx, monad_error_t *error, int shape) {
  const monad_value_t *cursor;
  float position[3] = {0.0f, 0.0f, 0.0f};
  float dimensions[3] = {0.0f, 0.0f, 0.0f};
  double mass = 1.0, friction = 0.45, restitution = 0.15;
  unsigned seen = 0;

  if (!physics_write_allowed(error) || argc != 1 || !args || !out ||
      !obs_host_owner(ctx))
    return obs_host_invalid(error, "expected one proper keyword option list");

  cursor = args[0];
  while (monad_value_kind(cursor) == MONAD_VALUE_CONS) {
    const monad_value_t *key = monad_value_car_borrowed(cursor);
    cursor = monad_value_cdr_borrowed(cursor);
    if (monad_value_kind(cursor) != MONAD_VALUE_CONS)
      return obs_host_invalid(error, "expected keyword/value pairs");
    const monad_value_t *value = monad_value_car_borrowed(cursor);
    cursor = monad_value_cdr_borrowed(cursor);

    const char *key_name = NULL;
    size_t key_length = 0;
    if (!key || monad_value_kind(key) != MONAD_VALUE_SYMBOL ||
        monad_value_bytes(key, &key_name, &key_length, error) != MONAD_OK)
      return obs_host_invalid(error, "expected keyword/value pairs");

    unsigned bit = 0;
    if (key_length == 7 && memcmp(key_name, ":radius", 7) == 0 && shape == 1)
      bit = 1u << 0;
    else if (key_length == 9 && memcmp(key_name, ":position", 9) == 0)
      bit = 1u << 1;
    else if (key_length == 5 && memcmp(key_name, ":mass", 5) == 0)
      bit = 1u << 2;
    else if (key_length == 9 && memcmp(key_name, ":friction", 9) == 0)
      bit = 1u << 3;
    else if (key_length == 12 && memcmp(key_name, ":restitution", 12) == 0)
      bit = 1u << 4;
    else if (key_length == 12 && memcmp(key_name, ":half-extents", 12) == 0 &&
             shape == 2)
      bit = 1u << 5;
    else
      return obs_host_invalid(error, "unknown physics constructor option");
    if (seen & bit)
      return obs_host_invalid(error, "duplicate physics constructor option");
    seen |= bit;

    if (bit == (1u << 1) || bit == (1u << 5)) {
      const monad_value_t *component = value;
      float vector[3];
      for (int i = 0; i < 3; ++i) {
        if (monad_value_kind(component) != MONAD_VALUE_CONS)
          return obs_host_invalid(error, "vector option requires exactly XYZ");
        const monad_value_t *element = monad_value_car_borrowed(component);
        double number = 0.0;
        if (monad_value_as_f64(element, &number, error) != MONAD_OK ||
            !isfinite(number) || fabs(number) > 1.0e9)
          return obs_host_invalid(
              error, "vector components must be finite and bounded");
        vector[i] = (float)number;
        component = monad_value_cdr_borrowed(component);
      }
      if (monad_value_kind(component) != MONAD_VALUE_NIL)
        return obs_host_invalid(error, "vector option requires exactly XYZ");
      memcpy(bit == (1u << 1) ? position : dimensions, vector, sizeof(vector));
    } else {
      double number = 0.0;
      if (monad_value_as_f64(value, &number, error) != MONAD_OK ||
          !isfinite(number) || fabs(number) > 1.0e9)
        return obs_host_invalid(error,
                                "numeric options must be finite and bounded");
      if (bit == (1u << 0))
        dimensions[0] = (float)number;
      else if (bit == (1u << 2))
        mass = number;
      else if (bit == (1u << 3))
        friction = number;
      else if (bit == (1u << 4))
        restitution = number;
    }
  }
  if (monad_value_kind(cursor) != MONAD_VALUE_NIL)
    return obs_host_invalid(error, "expected a proper option list");
  const unsigned required = shape == 1 ? (1u << 0) : (1u << 5);
  if (!(seen & required))
    return obs_host_invalid(error, "required shape option is missing");
  if (mass < 0.0 || mass > 1.0e9 || friction < 0.0 || friction > 1.0 ||
      restitution < 0.0 || restitution > 1.0)
    return obs_host_invalid(error,
                            "mass >= 0; friction and restitution in [0,1]");

  void *body = physics_body_create(shape, position, dimensions, (float)mass,
                                   (float)friction, (float)restitution);
  if (!body)
    return obs_host_invalid(error, "Jolt could not create the requested body");
  if (!obs_host_borrow(space, ctx, PHYSICS_BODY_REF, body,
                       obs_host_epoch(ctx, physics_body_epoch()), out, error)) {
    (void)physics_body_destroy(body);
    return error ? error->status : MONAD_ERROR_OUT_OF_MEMORY;
  }
  return MONAD_OK;
}

static monad_status_t
physics_sphere_options_host(monad_object_space_t *space, size_t argc,
                            monad_value_t *const *args, monad_value_t **out,
                            void *ctx, monad_error_t *error) {
  return physics_options_body_create_host(space, argc, args, out, ctx, error,
                                          1);
}

static monad_status_t physics_box_options_host(monad_object_space_t *space,
                                               size_t argc,
                                               monad_value_t *const *args,
                                               monad_value_t **out, void *ctx,
                                               monad_error_t *error) {
  return physics_options_body_create_host(space, argc, args, out, ctx, error,
                                          2);
}

static monad_status_t physics_body_destroy_host(monad_object_space_t *space,
                                                size_t argc,
                                                monad_value_t *const *args,
                                                monad_value_t **out, void *ctx,
                                                monad_error_t *error) {
  void *body = NULL;
  if (!physics_write_allowed(error) || argc != 1 || !args || !out ||
      !physics_body_value(args[0], ctx, &body, error) ||
      !physics_body_destroy(body))
    return obs_host_invalid(error,
                            "physics-body-destroy!: expected a live body");
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t script_body_vector_read(monad_object_space_t *space,
                                              size_t argc,
                                              monad_value_t *const *args,
                                              monad_value_t **out, void *ctx,
                                              monad_error_t *error, int axis,
                                              bool velocity) {
  void *body = NULL;
  float value[3];
  if (argc != 1 || !args || !out ||
      !physics_body_value(args[0], ctx, &body, error) ||
      !(velocity ? physics_body_get_velocity(body, value)
                 : physics_body_get_position(body, value)))
    return obs_host_invalid(error, "expected a live physics body");
  return monad_value_make_f64(space, value[axis], out, error);
}

#define SCRIPT_BODY_READER(NAME, AXIS, VELOCITY)                               \
  static monad_status_t NAME(monad_object_space_t *space, size_t argc,         \
                             monad_value_t *const *args, monad_value_t **out,  \
                             void *ctx, monad_error_t *error) {                \
    return script_body_vector_read(space, argc, args, out, ctx, error, AXIS,   \
                                   VELOCITY);                                  \
  }
SCRIPT_BODY_READER(script_body_x, 0, false)
SCRIPT_BODY_READER(script_body_y, 1, false)
SCRIPT_BODY_READER(script_body_z, 2, false)
SCRIPT_BODY_READER(script_body_vx, 0, true)
SCRIPT_BODY_READER(script_body_vy, 1, true)
SCRIPT_BODY_READER(script_body_vz, 2, true)
#undef SCRIPT_BODY_READER

static monad_status_t
script_body_vector_set(monad_object_space_t *space, size_t argc,
                       monad_value_t *const *args, monad_value_t **out,
                       void *ctx, monad_error_t *error, bool velocity) {
  void *body = NULL;
  float value[3];
  if (!physics_write_allowed(error) || argc != 4 || !args || !out ||
      !physics_body_value(args[0], ctx, &body, error) ||
      !read_vector(args, value, error) ||
      !(velocity ? physics_body_set_velocity(body, value)
                 : physics_body_set_position(body, value)))
    return obs_host_invalid(error, "expected a live body and finite XYZ; "
                                   "velocity requires a dynamic body");
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t script_body_position_set(monad_object_space_t *space,
                                               size_t argc,
                                               monad_value_t *const *args,
                                               monad_value_t **out, void *ctx,
                                               monad_error_t *error) {
  return script_body_vector_set(space, argc, args, out, ctx, error, false);
}
static monad_status_t script_body_velocity_set(monad_object_space_t *space,
                                               size_t argc,
                                               monad_value_t *const *args,
                                               monad_value_t **out, void *ctx,
                                               monad_error_t *error) {
  return script_body_vector_set(space, argc, args, out, ctx, error, true);
}

static monad_status_t script_body_apply(monad_object_space_t *space,
                                        size_t argc, monad_value_t *const *args,
                                        monad_value_t **out, void *ctx,
                                        monad_error_t *error, int operation) {
  void *body = NULL;
  float value[3];
  if (!physics_write_allowed(error) || argc != 4 || !args || !out ||
      !physics_body_value(args[0], ctx, &body, error) ||
      !read_vector(args, value, error) ||
      !physics_body_apply(body, operation, value))
    return obs_host_invalid(
        error, "physics operation requires a live dynamic body and finite XYZ");
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}
#define SCRIPT_BODY_APPLY(NAME, OP)                                            \
  static monad_status_t NAME(monad_object_space_t *space, size_t argc,         \
                             monad_value_t *const *args, monad_value_t **out,  \
                             void *ctx, monad_error_t *error) {                \
    return script_body_apply(space, argc, args, out, ctx, error, OP);          \
  }
SCRIPT_BODY_APPLY(script_body_force, 0)
SCRIPT_BODY_APPLY(script_body_impulse, 1)
SCRIPT_BODY_APPLY(script_body_torque, 2)
SCRIPT_BODY_APPLY(script_body_angular_impulse, 3)
#undef SCRIPT_BODY_APPLY

static monad_status_t script_body_active(monad_object_space_t *space,
                                         size_t argc,
                                         monad_value_t *const *args,
                                         monad_value_t **out, void *ctx,
                                         monad_error_t *error) {
  void *body = NULL;
  bool active = false;
  if (argc != 1 || !args || !out ||
      !physics_body_value(args[0], ctx, &body, error) ||
      !physics_body_is_active(body, &active))
    return obs_host_invalid(error, "expected a live physics body");
  *out = monad_value_bool(space, active);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t script_body_active_set(monad_object_space_t *space,
                                             size_t argc,
                                             monad_value_t *const *args,
                                             monad_value_t **out, void *ctx,
                                             monad_error_t *error) {
  void *body = NULL;
  if (!physics_write_allowed(error) || argc != 2 || !args || !out ||
      monad_value_kind(args[1]) != MONAD_VALUE_BOOL ||
      !physics_body_value(args[0], ctx, &body, error) ||
      !physics_body_set_active(body, monad_value_is_true(args[1])))
    return obs_host_invalid(
        error, "activation requires a live dynamic body and Boolean");
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

#define MESH_FLOAT_READER(NAME, FIELD, DOC)                                    \
  static monad_status_t NAME(monad_object_space_t *space, size_t argc,         \
                             monad_value_t *const *args, monad_value_t **out,  \
                             void *ctx, monad_error_t *error) {                \
    Mesh *mesh = NULL;                                                         \
    if (argc != 1 || !args || !out ||                                          \
        !physics_mesh_value(args[0], ctx, &mesh, error))                       \
      return obs_host_invalid(error, "expected a live scene mesh");            \
    return monad_value_make_f64(space, mesh->FIELD, out, error);               \
  }

static monad_status_t collider_type(monad_object_space_t *space, size_t argc,
                                    monad_value_t *const *args,
                                    monad_value_t **out, void *ctx,
                                    monad_error_t *error) {
  Mesh *mesh = NULL;
  if (argc != 1 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error))
    return obs_host_invalid(error, "expected a live scene mesh");
  return monad_value_make_i64(space, mesh->collider_type, out, error);
}

static monad_status_t mesh_match(monad_object_space_t *space, size_t argc,
                                 monad_value_t *const *args, monad_value_t **out,
                                 void *ctx, monad_error_t *error) {
  Mesh *mesh = NULL;
  int64_t kind = 0;
  if (argc != 2 || !args || !out || !physics_mesh_value(args[0], ctx, &mesh, error) ||
      monad_value_as_i64(args[1], &kind, error) != MONAD_OK || kind < 0 ||
      kind >= OBS_COLLIDER_COUNT)
    return obs_host_invalid(error, "expected a live scene mesh and a collider 0..6");
  float match[OBS_COLLIDER_COUNT];
  (void)physics_mesh_match(mesh, match);
  return monad_value_make_f64(space, match[kind], out, error);
}

static monad_status_t mesh_collider_set(monad_object_space_t *space, size_t argc,
                                        monad_value_t *const *args, monad_value_t **out,
                                        void *ctx, monad_error_t *error) {
  Mesh *mesh = NULL;
  int64_t kind = -1;
  if (!physics_write_allowed(error) || argc != 2 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error) ||
      monad_value_as_i64(args[1], &kind, error) != MONAD_OK || kind < 0 ||
      kind >= OBS_COLLIDER_COUNT)
    return obs_host_invalid(error, "expected a live scene mesh and a collider 0..6");
  const bool made = physics_mesh_set_collider(mesh, (ObsColliderKind)kind);
  extern bool scene_topology_dirty;
  scene_topology_dirty = true;
  *out = monad_value_bool(space, made);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t physics_ready(monad_object_space_t *space, size_t argc,
                                    monad_value_t *const *args,
                                    monad_value_t **out, void *ctx,
                                    monad_error_t *error) {
  (void)args;
  if (argc != 0 || !out || !obs_host_owner(ctx))
    return obs_host_invalid(error, "physics-ready? requires the engine thread");
  *out = monad_value_bool(space, physics_is_initialized());
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

MESH_FLOAT_READER(mesh_mass, mass, "Mass in kilograms.")
MESH_FLOAT_READER(mesh_friction, friction, "Jolt friction coefficient.")
MESH_FLOAT_READER(mesh_restitution, restitution,
                  "Jolt restitution coefficient.")

MESH_FLOAT_READER(mesh_toughness, toughness,
                  "Energy of a blow that breaks it, in joules.")

static monad_status_t mesh_toughness_set(monad_object_space_t *space, size_t argc,
                                         monad_value_t *const *args,
                                         monad_value_t **out, void *ctx,
                                         monad_error_t *error) {
  Mesh *mesh = NULL;
  double joules = 0.0;
  if (!physics_write_allowed(error) || argc != 2 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error) ||
      monad_value_as_f64(args[1], &joules, error) != MONAD_OK ||
      !isfinite(joules) || joules < 0.0 || joules > 1.0e12)
    return obs_host_invalid(error, "expected a live mesh and joules, 0 for invincible");
  mesh->toughness = (float)joules;
  *out = monad_value_bool(space, true);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

/* One function for both: `ctx` of the entry cannot tell them apart. */
static monad_status_t mesh_break(monad_object_space_t *space, size_t argc,
                                 monad_value_t *const *args, monad_value_t **out,
                                 void *ctx, monad_error_t *error, bool mend) {
  Mesh *mesh = NULL;
  if (!physics_write_allowed(error) || argc != 1 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error))
    return obs_host_invalid(error, "expected a live scene mesh");
  const size_t index = (size_t)(mesh - scene->meshes.items);
  *out = monad_value_bool(space, mend ? obs_shatter_mend(index)
                                      : obs_shatter(index, NULL, NULL));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t mesh_shatter(monad_object_space_t *space, size_t argc,
                                   monad_value_t *const *args, monad_value_t **out,
                                   void *ctx, monad_error_t *error) {
  return mesh_break(space, argc, args, out, ctx, error, false);
}

static monad_status_t mesh_mend(monad_object_space_t *space, size_t argc,
                                monad_value_t *const *args, monad_value_t **out,
                                void *ctx, monad_error_t *error) {
  return mesh_break(space, argc, args, out, ctx, error, true);
}

static monad_status_t mesh_body_exists(monad_object_space_t *space, size_t argc,
                                       monad_value_t *const *args,
                                       monad_value_t **out, void *ctx,
                                       monad_error_t *error) {
  Mesh *mesh = NULL;
  if (argc != 1 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error))
    return obs_host_invalid(error, "expected a live scene mesh");
  *out = monad_value_bool(space, physics_mesh_has_body(mesh));
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t mesh_configure(monad_object_space_t *space, size_t argc,
                                     monad_value_t *const *args,
                                     monad_value_t **out, void *ctx,
                                     monad_error_t *error) {
  Mesh *mesh = NULL;
  int64_t collider = -1;
  double mass = 0.0, friction = 0.0, restitution = 0.0;
  if (!physics_write_allowed(error) || argc != 5 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error) ||
      monad_value_as_i64(args[1], &collider, error) != MONAD_OK ||
      monad_value_as_f64(args[2], &mass, error) != MONAD_OK ||
      monad_value_as_f64(args[3], &friction, error) != MONAD_OK ||
      monad_value_as_f64(args[4], &restitution, error) != MONAD_OK ||
      collider < 0 || collider >= OBS_COLLIDER_COUNT || !isfinite(mass) || mass < 0.0 ||
      mass > 1.0e9 || !isfinite(friction) || friction < 0.0 || friction > 1.0 ||
      !isfinite(restitution) || restitution < 0.0 || restitution > 1.0)
    return obs_host_invalid(error,
                            "mesh-physics-configure!: collider 0..6, mass >= "
                            "0, friction/restitution 0..1 required");

  const int old_collider = mesh->collider_type;
  const float old_mass = mesh->mass;
  const float old_friction = mesh->friction;
  const float old_restitution = mesh->restitution;
  mesh->collider_type = (int)collider;
  mesh->mass = (float)mass;
  mesh->friction = (float)friction;
  mesh->restitution = (float)restitution;
  if (!physics_rebuild_mesh(mesh)) {
    mesh->collider_type = old_collider;
    mesh->mass = old_mass;
    mesh->friction = old_friction;
    mesh->restitution = old_restitution;
    (void)physics_rebuild_mesh(mesh);
    return obs_host_invalid(error,
                            "Jolt could not create the requested mesh body");
  }
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t
mesh_physics_scalar_set(monad_object_space_t *space, size_t argc,
                        monad_value_t *const *args, monad_value_t **out,
                        void *ctx, monad_error_t *error, bool set_friction) {
  Mesh *mesh = NULL;
  double value = 0.0;
  if (!physics_write_allowed(error) || argc != 2 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error) ||
      monad_value_as_f64(args[1], &value, error) != MONAD_OK ||
      !isfinite(value) || value < 0.0 || value > 1.0)
    return obs_host_invalid(error,
                            "expected a live mesh and a coefficient in [0,1]");
  const bool has_body = physics_mesh_has_body(mesh);
  if (has_body &&
      !(set_friction ? physics_mesh_set_friction(mesh, (float)value)
                     : physics_mesh_set_restitution(mesh, (float)value)))
    return obs_host_invalid(error, "Jolt rejected the material coefficient");
  if (!has_body) {
    if (set_friction)
      mesh->friction = (float)value;
    else
      mesh->restitution = (float)value;
  }
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t mesh_friction_set(monad_object_space_t *space,
                                        size_t argc, monad_value_t *const *args,
                                        monad_value_t **out, void *ctx,
                                        monad_error_t *error) {
  return mesh_physics_scalar_set(space, argc, args, out, ctx, error, true);
}

static monad_status_t mesh_restitution_set(monad_object_space_t *space,
                                           size_t argc,
                                           monad_value_t *const *args,
                                           monad_value_t **out, void *ctx,
                                           monad_error_t *error) {
  return mesh_physics_scalar_set(space, argc, args, out, ctx, error, false);
}

static monad_status_t mesh_body_bool(monad_object_space_t *space, size_t argc,
                                     monad_value_t *const *args,
                                     monad_value_t **out, void *ctx,
                                     monad_error_t *error, int query) {
  Mesh *mesh = NULL;
  bool value = false;
  if (argc != 1 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error))
    return obs_host_invalid(error, "expected a live scene mesh");
  bool ok = query == 0 ? physics_mesh_is_active(mesh, &value)
                       : physics_mesh_is_sensor(mesh, &value);
  if (!ok)
    return obs_host_invalid(error, "mesh has no live Jolt body");
  *out = monad_value_bool(space, value);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t mesh_active(monad_object_space_t *space, size_t argc,
                                  monad_value_t *const *args,
                                  monad_value_t **out, void *ctx,
                                  monad_error_t *error) {
  return mesh_body_bool(space, argc, args, out, ctx, error, 0);
}

static monad_status_t mesh_sensor(monad_object_space_t *space, size_t argc,
                                  monad_value_t *const *args,
                                  monad_value_t **out, void *ctx,
                                  monad_error_t *error) {
  return mesh_body_bool(space, argc, args, out, ctx, error, 1);
}

static monad_status_t mesh_body_flag_set(monad_object_space_t *space,
                                         size_t argc,
                                         monad_value_t *const *args,
                                         monad_value_t **out, void *ctx,
                                         monad_error_t *error, bool active) {
  Mesh *mesh = NULL;
  if (!physics_write_allowed(error) || argc != 2 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error) ||
      monad_value_kind(args[1]) != MONAD_VALUE_BOOL)
    return obs_host_invalid(error, "expected a live mesh and Boolean");
  const bool value = monad_value_is_true(args[1]);
  const bool ok = active ? physics_mesh_set_active(mesh, value)
                         : physics_mesh_set_sensor(mesh, value);
  if (!ok)
    return obs_host_invalid(error, "operation requires a live Jolt body");
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t mesh_active_set(monad_object_space_t *space, size_t argc,
                                      monad_value_t *const *args,
                                      monad_value_t **out, void *ctx,
                                      monad_error_t *error) {
  return mesh_body_flag_set(space, argc, args, out, ctx, error, true);
}

static monad_status_t mesh_sensor_set(monad_object_space_t *space, size_t argc,
                                      monad_value_t *const *args,
                                      monad_value_t **out, void *ctx,
                                      monad_error_t *error) {
  return mesh_body_flag_set(space, argc, args, out, ctx, error, false);
}

static monad_status_t mesh_vector_read(monad_object_space_t *space, size_t argc,
                                       monad_value_t *const *args,
                                       monad_value_t **out, void *ctx,
                                       monad_error_t *error, int axis,
                                       bool angular) {
  Mesh *mesh = NULL;
  float values[3];
  if (argc != 1 || !args || !out || axis < 0 || axis > 2 ||
      !physics_mesh_value(args[0], ctx, &mesh, error) ||
      !physics_mesh_get_velocity(mesh, angular, values))
    return obs_host_invalid(error, "expected a live mesh with a Jolt body");
  return monad_value_make_f64(space, values[axis], out, error);
}

#define VELOCITY_READER(NAME, AXIS, ANGULAR)                                   \
  static monad_status_t NAME(monad_object_space_t *space, size_t argc,         \
                             monad_value_t *const *args, monad_value_t **out,  \
                             void *ctx, monad_error_t *error) {                \
    return mesh_vector_read(space, argc, args, out, ctx, error, AXIS,          \
                            ANGULAR);                                          \
  }
VELOCITY_READER(linear_velocity_x, 0, false)
VELOCITY_READER(linear_velocity_y, 1, false)
VELOCITY_READER(linear_velocity_z, 2, false)
VELOCITY_READER(angular_velocity_x, 0, true)
VELOCITY_READER(angular_velocity_y, 1, true)
VELOCITY_READER(angular_velocity_z, 2, true)
#undef VELOCITY_READER

static bool read_vector(monad_value_t *const *args, float value[3],
                        monad_error_t *error) {
  for (int axis = 0; axis < 3; ++axis) {
    double component = 0.0;
    if (monad_value_as_f64(args[axis + 1], &component, error) != MONAD_OK ||
        !isfinite(component) || fabs(component) > 1.0e9)
      return false;
    value[axis] = (float)component;
  }
  return true;
}

static monad_status_t mesh_velocity_set(monad_object_space_t *space,
                                        size_t argc, monad_value_t *const *args,
                                        monad_value_t **out, void *ctx,
                                        monad_error_t *error, bool angular) {
  Mesh *mesh = NULL;
  float vector[3];
  if (!physics_write_allowed(error) || argc != 4 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error) ||
      !read_vector(args, vector, error) ||
      !physics_mesh_set_velocity(mesh, angular, vector))
    return obs_host_invalid(
        error,
        "velocity write requires a live dynamic Jolt body and finite XYZ");
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t linear_velocity_set(monad_object_space_t *space,
                                          size_t argc,
                                          monad_value_t *const *args,
                                          monad_value_t **out, void *ctx,
                                          monad_error_t *error) {
  return mesh_velocity_set(space, argc, args, out, ctx, error, false);
}

static monad_status_t angular_velocity_set(monad_object_space_t *space,
                                           size_t argc,
                                           monad_value_t *const *args,
                                           monad_value_t **out, void *ctx,
                                           monad_error_t *error) {
  return mesh_velocity_set(space, argc, args, out, ctx, error, true);
}

static monad_status_t mesh_apply(monad_object_space_t *space, size_t argc,
                                 monad_value_t *const *args,
                                 monad_value_t **out, void *ctx,
                                 monad_error_t *error, int operation) {
  Mesh *mesh = NULL;
  float vector[3];
  if (!physics_write_allowed(error) || argc != 4 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error) ||
      !read_vector(args, vector, error) ||
      !physics_mesh_apply(mesh, operation, vector))
    return obs_host_invalid(
        error,
        "Jolt force operation requires a live dynamic body and finite XYZ");
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

#define APPLY_CALLBACK(NAME, OP)                                               \
  static monad_status_t NAME(monad_object_space_t *space, size_t argc,         \
                             monad_value_t *const *args, monad_value_t **out,  \
                             void *ctx, monad_error_t *error) {                \
    return mesh_apply(space, argc, args, out, ctx, error, OP);                 \
  }
APPLY_CALLBACK(apply_force, 0)
APPLY_CALLBACK(apply_impulse, 1)
APPLY_CALLBACK(apply_torque, 2)
APPLY_CALLBACK(apply_angular_impulse, 3)
#undef APPLY_CALLBACK

static monad_status_t mesh_gravity_factor(monad_object_space_t *space,
                                          size_t argc,
                                          monad_value_t *const *args,
                                          monad_value_t **out, void *ctx,
                                          monad_error_t *error) {
  Mesh *mesh = NULL;
  float factor = 0.0f;
  if (argc != 1 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error) ||
      !physics_mesh_get_gravity_factor(mesh, &factor))
    return obs_host_invalid(error, "expected a live mesh with a Jolt body");
  return monad_value_make_f64(space, factor, out, error);
}

static monad_status_t mesh_gravity_factor_set(monad_object_space_t *space,
                                              size_t argc,
                                              monad_value_t *const *args,
                                              monad_value_t **out, void *ctx,
                                              monad_error_t *error) {
  Mesh *mesh = NULL;
  double factor = 0.0;
  if (!physics_write_allowed(error) || argc != 2 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error) ||
      monad_value_as_f64(args[1], &factor, error) != MONAD_OK ||
      !isfinite(factor) || fabs(factor) > 1000.0 ||
      !physics_mesh_set_gravity_factor(mesh, (float)factor))
    return obs_host_invalid(error, "gravity factor write requires a live body "
                                   "and finite factor in [-1000,1000]");
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t mesh_motion_quality(monad_object_space_t *space,
                                          size_t argc,
                                          monad_value_t *const *args,
                                          monad_value_t **out, void *ctx,
                                          monad_error_t *error) {
  Mesh *mesh = NULL;
  int quality = -1;
  if (argc != 1 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error) ||
      !physics_mesh_get_motion_quality(mesh, &quality))
    return obs_host_invalid(error, "expected a live mesh with a Jolt body");
  return monad_value_make_i64(space, quality, out, error);
}

static monad_status_t mesh_motion_quality_set(monad_object_space_t *space,
                                              size_t argc,
                                              monad_value_t *const *args,
                                              monad_value_t **out, void *ctx,
                                              monad_error_t *error) {
  Mesh *mesh = NULL;
  int64_t quality = -1;
  if (!physics_write_allowed(error) || argc != 2 || !args || !out ||
      !physics_mesh_value(args[0], ctx, &mesh, error) ||
      monad_value_as_i64(args[1], &quality, error) != MONAD_OK || quality < 0 ||
      quality > 1 || !physics_mesh_set_motion_quality(mesh, (int)quality))
    return obs_host_invalid(
        error,
        "motion quality is 0 (discrete) or 1 (linear cast), on a live body");
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static monad_status_t gravity_component(monad_object_space_t *space,
                                        size_t argc, monad_value_t *const *args,
                                        monad_value_t **out, void *ctx,
                                        monad_error_t *error, int axis) {
  (void)args;
  float gravity[3];
  if (argc != 0 || !out || !obs_host_owner(ctx) ||
      !physics_get_gravity(gravity))
    return obs_host_invalid(error, "Jolt world gravity is unavailable");
  return monad_value_make_f64(space, gravity[axis], out, error);
}

#define GRAVITY_READER(NAME, AXIS)                                             \
  static monad_status_t NAME(monad_object_space_t *space, size_t argc,         \
                             monad_value_t *const *args, monad_value_t **out,  \
                             void *ctx, monad_error_t *error) {                \
    return gravity_component(space, argc, args, out, ctx, error, AXIS);        \
  }
GRAVITY_READER(gravity_x, 0)
GRAVITY_READER(gravity_y, 1)
GRAVITY_READER(gravity_z, 2)
#undef GRAVITY_READER

static monad_status_t gravity_set(monad_object_space_t *space, size_t argc,
                                  monad_value_t *const *args,
                                  monad_value_t **out, void *ctx,
                                  monad_error_t *error) {
  float vector[3];
  double values[3];
  if (!physics_write_allowed(error) || argc != 3 || !args || !out ||
      !obs_host_owner(ctx))
    return obs_host_invalid(error, "physics-gravity!: expected finite XYZ");
  for (int axis = 0; axis < 3; ++axis) {
    if (monad_value_as_f64(args[axis], &values[axis], error) != MONAD_OK ||
        !isfinite(values[axis]) || fabs(values[axis]) > 1.0e9)
      return obs_host_invalid(error, "physics-gravity!: expected finite XYZ");
    vector[axis] = (float)values[axis];
  }
  if (!physics_set_gravity(vector))
    return obs_host_invalid(error, "Jolt world gravity is unavailable");
  *out = monad_value_nil(space);
  return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
}

static bool read_ray(monad_value_t *const *args, float origin[3],
                     float direction[3], float *max_distance,
                     monad_error_t *error) {
  for (int i = 0; i < 7; ++i) {
    double value = 0.0;
    if (monad_value_as_f64(args[i], &value, error) != MONAD_OK ||
        !isfinite(value) || fabs(value) > 1.0e9)
      return false;
    if (i < 3)
      origin[i] = (float)value;
    else if (i < 6)
      direction[i - 3] = (float)value;
    else
      *max_distance = (float)value;
  }
  return *max_distance > 0.0f;
}

static monad_status_t
physics_raycast_host(monad_object_space_t *space, size_t argc,
                     monad_value_t *const *args, monad_value_t **out, void *ctx,
                     monad_error_t *error, bool return_distance) {
  float origin[3], direction[3], max_distance = 0.0f, distance = 0.0f;
  float position[3];
  if (argc != 7 || !args || !out || !obs_host_owner(ctx) ||
      !read_ray(args, origin, direction, &max_distance, error))
    return obs_host_invalid(error, "physics-raycast: expected origin XYZ, "
                                   "direction XYZ and positive max distance");
  const bool hit =
      physics_raycast(origin, direction, max_distance, &distance, position);
  if (!return_distance) {
    *out = monad_value_bool(space, hit);
    return *out ? MONAD_OK : MONAD_ERROR_OUT_OF_MEMORY;
  }
  return monad_value_make_f64(space, hit ? distance : -1.0, out, error);
}

static monad_status_t physics_raycast_hit(monad_object_space_t *space,
                                          size_t argc,
                                          monad_value_t *const *args,
                                          monad_value_t **out, void *ctx,
                                          monad_error_t *error) {
  return physics_raycast_host(space, argc, args, out, ctx, error, false);
}

static monad_status_t physics_raycast_distance(monad_object_space_t *space,
                                               size_t argc,
                                               monad_value_t *const *args,
                                               monad_value_t **out, void *ctx,
                                               monad_error_t *error) {
  return physics_raycast_host(space, argc, args, out, ctx, error, true);
}

static monad_status_t physics_point_overlap_count_host(
    monad_object_space_t *space, size_t argc, monad_value_t *const *args,
    monad_value_t **out, void *ctx, monad_error_t *error) {
  float point[3];
  uint64_t count = 0;
  if (argc != 3 || !args || !out || !obs_host_owner(ctx))
    return obs_host_invalid(error,
                            "physics-point-overlap-count: expected point XYZ");
  for (int axis = 0; axis < 3; ++axis) {
    double value = 0.0;
    if (monad_value_as_f64(args[axis], &value, error) != MONAD_OK ||
        !isfinite(value) || fabs(value) > 1.0e9)
      return obs_host_invalid(
          error, "physics-point-overlap-count: expected finite bounded XYZ");
    point[axis] = (float)value;
  }
  if (!physics_point_overlap_count(point, &count) || count > INT64_MAX)
    return obs_host_invalid(error, "Jolt point-overlap query failed");
  return monad_value_make_i64(space, (int64_t)count, out, error);
}

bool obs_monad_register_physics_api(ObsMonadRuntime *host,
                                    monad_error_t *error) {
  static const ObsHostBinding entries[] = {
      {"physics-ready?",
       "True when Obsidian's Jolt PhysicsSystem is initialized.", 0,
       physics_ready, NULL},
      {"mesh-collider-type", "Collider: 0 none, 1 box, 2 ball, 3 pill, 4 cylinder, 5 hull, 6 exact.", 1,
       collider_type, NULL},
      {"mesh-collider-match",
       "How well a kind of collider matches the shape of a mesh, 0..1.", 2,
       mesh_match, NULL},
      {"mesh-collider!", "Give a mesh a collider of this kind, 0 for none; f if it cannot be made.", 2,
       mesh_collider_set, NULL},
      {"mesh-mass", "Body mass in kilograms; 0 means static.", 1, mesh_mass,
       NULL},
      {"mesh-friction", "Jolt body friction coefficient.", 1, mesh_friction,
       NULL},
      {"mesh-restitution", "Jolt body restitution coefficient.", 1,
       mesh_restitution, NULL},
      {"mesh-toughness", "Joules it takes to break it; 0 is invincible.", 1,
       mesh_toughness, NULL},
      {"mesh-toughness!", "Set the joules it takes to break it; 0 is invincible.", 2,
       mesh_toughness_set, NULL},
      {"mesh-shatter!", "Break it into its pieces now.", 1, mesh_shatter, NULL},
      {"mesh-mend!", "Put a broken mesh back in one piece.", 1, mesh_mend, NULL},
      {"mesh-physics-body?", "Whether this mesh currently owns a Jolt body.", 1,
       mesh_body_exists, NULL},
      {"mesh-physics-configure!",
       "Set collider, mass, friction, and restitution; rebuild the scene-owned "
       "Jolt body.",
       5, mesh_configure, NULL},
      {"mesh-physics-friction!", "Set stored and live Jolt friction, in [0,1].",
       2, mesh_friction_set, NULL},
      {"mesh-physics-restitution!",
       "Set stored and live Jolt restitution, in [0,1].", 2,
       mesh_restitution_set, NULL},
      {"mesh-physics-active?", "Whether the dynamic Jolt body is active.", 1,
       mesh_active, NULL},
      {"mesh-physics-active!", "Activate/deactivate a dynamic Jolt body.", 2,
       mesh_active_set, NULL},
      {"mesh-physics-sensor?", "Whether the Jolt body is a sensor.", 1,
       mesh_sensor, NULL},
      {"mesh-physics-sensor!", "Set the Jolt sensor flag.", 2, mesh_sensor_set,
       NULL},
      {"mesh-linear-velocity-x", "Jolt linear velocity X in meters/second.", 1,
       linear_velocity_x, NULL},
      {"mesh-linear-velocity-y", "Jolt linear velocity Y in meters/second.", 1,
       linear_velocity_y, NULL},
      {"mesh-linear-velocity-z", "Jolt linear velocity Z in meters/second.", 1,
       linear_velocity_z, NULL},
      {"mesh-angular-velocity-x", "Jolt angular velocity X in radians/second.",
       1, angular_velocity_x, NULL},
      {"mesh-angular-velocity-y", "Jolt angular velocity Y in radians/second.",
       1, angular_velocity_y, NULL},
      {"mesh-angular-velocity-z", "Jolt angular velocity Z in radians/second.",
       1, angular_velocity_z, NULL},
      {"mesh-linear-velocity!", "Set a dynamic body's linear velocity (m/s).",
       4, linear_velocity_set, NULL},
      {"mesh-angular-velocity!",
       "Set a dynamic body's angular velocity (rad/s).", 4,
       angular_velocity_set, NULL},
      {"mesh-apply-force!", "Apply force XYZ in newtons.", 4, apply_force,
       NULL},
      {"mesh-apply-impulse!", "Apply impulse XYZ in newton-seconds.", 4,
       apply_impulse, NULL},
      {"mesh-apply-torque!", "Apply torque XYZ in newton-meters.", 4,
       apply_torque, NULL},
      {"mesh-apply-angular-impulse!", "Apply angular impulse XYZ.", 4,
       apply_angular_impulse, NULL},
      {"mesh-gravity-factor", "Read per-body multiplier on world gravity.", 1,
       mesh_gravity_factor, NULL},
      {"mesh-gravity-factor!",
       "Set per-body gravity multiplier (negative values invert gravity).", 2,
       mesh_gravity_factor_set, NULL},
      {"mesh-motion-quality", "Motion quality: 0 discrete, 1 linear cast.", 1,
       mesh_motion_quality, NULL},
      {"mesh-motion-quality!",
       "Set motion quality: 0 discrete or 1 linear cast.", 2,
       mesh_motion_quality_set, NULL},
      {"physics-gravity-x", "Read Jolt world gravity X in m/s^2.", 0, gravity_x,
       NULL},
      {"physics-gravity-y", "Read Jolt world gravity Y in m/s^2.", 0, gravity_y,
       NULL},
      {"physics-gravity-z", "Read Jolt world gravity Z in m/s^2.", 0, gravity_z,
       NULL},
      {"physics-gravity!", "Set Jolt world gravity XYZ in m/s^2.", 3,
       gravity_set, NULL},
      {"physics-body-create!",
       "Create a standalone static/dynamic sphere (shape 1, radius in "
       "dimensions-X) or box (shape 2, half-extents XYZ) at position XYZ: "
       "shape px py pz dx dy dz mass friction restitution.",
       10, physics_body_create_host, NULL},
      {"physics-sphere-options!",
       "Create a standalone sphere from validated keyword/value pairs.", 1,
       physics_sphere_options_host, NULL},
      {"physics-box-options!",
       "Create a standalone box from validated keyword/value pairs.", 1,
       physics_box_options_host, NULL},
      {"physics-body-destroy!",
       "Destroy a standalone body; its Monad handle becomes stale.", 1,
       physics_body_destroy_host, NULL},
      {"physics-body-x", "Standalone body position X in meters.", 1,
       script_body_x, NULL},
      {"physics-body-y", "Standalone body position Y in meters.", 1,
       script_body_y, NULL},
      {"physics-body-z", "Standalone body position Z in meters.", 1,
       script_body_z, NULL},
      {"physics-body-vx", "Standalone body velocity X in meters/second.", 1,
       script_body_vx, NULL},
      {"physics-body-vy", "Standalone body velocity Y in meters/second.", 1,
       script_body_vy, NULL},
      {"physics-body-vz", "Standalone body velocity Z in meters/second.", 1,
       script_body_vz, NULL},
      {"physics-body-position!", "Teleport body to position XYZ in meters.", 4,
       script_body_position_set, NULL},
      {"physics-body-velocity!", "Set dynamic body velocity in meters/second.",
       4, script_body_velocity_set, NULL},
      {"physics-body-apply-force!",
       "Apply force XYZ in newtons to a dynamic body.", 4, script_body_force,
       NULL},
      {"physics-body-apply-impulse!",
       "Apply impulse XYZ in newton-seconds to a dynamic body.", 4,
       script_body_impulse, NULL},
      {"physics-body-apply-torque!",
       "Apply torque XYZ in newton-meters to a dynamic body.", 4,
       script_body_torque, NULL},
      {"physics-body-apply-angular-impulse!",
       "Apply angular impulse XYZ to a dynamic body.", 4,
       script_body_angular_impulse, NULL},
      {"physics-body-active?", "Read whether a standalone body is active.", 1,
       script_body_active, NULL},
      {"physics-body-active!", "Activate/deactivate a standalone dynamic body.",
       2, script_body_active_set, NULL},
      {"physics-raycast-hit?",
       "True when the finite ray (origin XYZ, direction XYZ, max distance) "
       "hits a Jolt body.",
       7, physics_raycast_hit, NULL},
      {"physics-raycast-distance",
       "Nearest ray hit distance in meters; -1.0 when the ray misses.", 7,
       physics_raycast_distance, NULL},
      {"physics-point-overlap-count",
       "Number of Jolt shape-overlap results at point XYZ (subshapes may count "
       "separately).",
       3, physics_point_overlap_count_host, NULL},
  };
  return obs_host_register(host, entries, sizeof(entries) / sizeof(entries[0]),
                           error);
}
