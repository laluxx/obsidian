/// physics — physics subsystem
#pragma once
#include "collider.h"
#include "renderer.h"
#include "surface.h"

/// Public interface

void physics_init(void);
void physics_cleanup(void);
void physics_step(float dt);
bool physics_is_initialized(void);
/* Makes the body its collider_type (an ObsColliderKind) and mass ask for. */
bool physics_rebuild_mesh(Mesh* m);
/* How well each kind of collider would match it, 0..1. Reads its triangles back
 * from the GPU, so not for every frame. */
bool physics_mesh_match(const Mesh *mesh, float match[OBS_COLLIDER_COUNT]);
/* Gives it one, or with NONE takes it away; as it was when that cannot be made. */
bool physics_mesh_set_collider(Mesh *mesh, ObsColliderKind kind);
/* The edges of a wrapped one, scaled but not turned; 0 for any other. */
uint32_t physics_mesh_wire(const Mesh *mesh, float (*segments)[2][3], uint32_t most);
void physics_destroy_body(Mesh* m);
void physics_set_transform(Mesh* m);
bool physics_mesh_has_body(const Mesh *mesh);
bool physics_mesh_is_active(const Mesh *mesh, bool *active);
bool physics_mesh_set_active(Mesh *mesh, bool active);
bool physics_mesh_is_sensor(const Mesh *mesh, bool *sensor);
bool physics_mesh_get_velocity(const Mesh *mesh, bool angular, float velocity[3]);
bool physics_mesh_set_velocity(Mesh *mesh, bool angular,
                               const float velocity[3]);
bool physics_mesh_apply(Mesh *mesh, int operation, const float vector[3]);
bool physics_mesh_get_gravity_factor(const Mesh *mesh, float *factor);
bool physics_mesh_set_gravity_factor(Mesh *mesh, float factor);
bool physics_mesh_set_sensor(Mesh *mesh, bool sensor);
bool physics_mesh_set_friction(Mesh *mesh, float friction);
bool physics_mesh_set_restitution(Mesh *mesh, float restitution);
bool physics_mesh_get_motion_quality(const Mesh *mesh, int *quality);
bool physics_mesh_set_motion_quality(Mesh *mesh, int quality);
bool physics_get_gravity(float gravity[3]);
bool physics_set_gravity(const float gravity[3]);
void *physics_body_create(int shape, const float position[3],
                          const float dimensions[3], float mass,
                          float friction, float restitution);
bool physics_body_destroy(void *body);
bool physics_body_get_position(void *body, float position[3]);
bool physics_body_set_position(void *body, const float position[3]);
bool physics_body_get_rotation(void *body, float turn[4]); /* xyzw */
bool physics_body_get_velocity(void *body, float velocity[3]);
bool physics_body_set_velocity(void *body, const float velocity[3]);
bool physics_body_apply(void *body, int operation, const float vector[3]);
bool physics_body_is_active(void *body, bool *active);
bool physics_body_set_active(void *body, bool active);
uint64_t physics_body_epoch(void);
int64_t physics_body_token(void *body);
uint32_t physics_body_id(void *body); /* 0 when it no longer exists */
void *physics_body_from_token(int64_t token);
bool physics_raycast(const float origin[3], const float direction[3],
                     float max_distance, float *distance,
                     float position[3]);
/* Material of whatever a short ray meets; false when it meets nothing. */
bool physics_raycast_surface(const float origin[3], const float direction[3],
                             float max_distance, ObsSurface *surface);
/* The same, naming the body it met; see Mesh.physics_body_id. */
bool physics_raycast_body(const float origin[3], const float direction[3],
                          float max_distance, uint32_t *body_id,
                          ObsSurface *surface);
/* The highest thing below a point that is none of `own`, and how high it is. */
bool physics_ground_below(const float from[3], float most, const uint32_t *own,
                          uint32_t own_count, float *height);
/* What a dynamic mesh is made of, for feet and falling things. */
bool physics_mesh_set_surface(Mesh *mesh, ObsSurface surface);
bool physics_point_overlap_count(const float point[3], uint64_t *count);

/// What happened in the last step

/* Two bodies meeting, as they were just before it changed them. */
typedef struct {
  uint32_t body[2];
  float velocity[2][3];
  float weighs[2];  /* kg; INFINITY for what cannot move */
  float at[3];
  float normal[3];  /* from the first to the second */
  float speed;      /* towards each other, m/s */
} PhysicsImpact;
/* One body lying on another. */
typedef struct {
  uint32_t upper, lower;
  float height, weighs; /* of the upper one */
} PhysicsRest;
/* Valid until the next physics_step(); when a step had more than fit, the rest
 * is left out. */
size_t physics_impacts(const PhysicsImpact **impacts);
size_t physics_rests(const PhysicsRest **rests);
/* Energy the blow had to give away, J. */
float physics_impact_energy(const PhysicsImpact *impact);

/// Any convex shape

/* Around its own origin; NULL when it cannot be made into one. */
void *physics_hull_create(const float (*points)[3], uint32_t count);
void physics_hull_free(void *hull);
/* Replaces the body of `mesh`, at its present place, using its mass. */
bool physics_mesh_set_hull(Mesh *mesh, const void *hull, ObsSurface surface);
/* Takes the body out of the world, or puts it back as it was. */
bool physics_mesh_set_present(Mesh *mesh, bool present);
bool physics_mesh_is_present(const Mesh *mesh);
ObsSurface physics_mesh_surface(const Mesh *mesh);
/* Whatever body this is; false when it cannot move. */
bool physics_set_velocity(uint32_t body_id, const float velocity[3]);

/* Level geometry without a render mesh. Bodies live until physics_cleanup().
 * rotation is an xyzw quaternion or NULL. Mesh vertices are in world space. */
bool physics_static_box_create(const float center[3],
                               const float half_extent[3],
                               const float rotation[4], ObsSurface surface);
/* The same box, but fixed to a mesh: it follows edits and is deleted with it. */
bool physics_mesh_attach_box(Mesh *mesh, const float half_extent[3],
                             ObsSurface surface);
/* The same in two halves: a shape may be made on any thread; standing it up and
 * taking it away again belong to the thread that steps. 0 for none. */
void *physics_mesh_shape_create(const float (*vertices)[3], uint32_t vertex_count, const uint32_t *indices, uint32_t index_count);
void physics_mesh_shape_free(void *shape);
uint32_t physics_static_shape_add(void *shape, ObsSurface surface); /* takes the shape */
void physics_static_shape_remove(uint32_t body);
bool physics_static_mesh_create(const float (*vertices)[3],
                                uint32_t vertex_count, const uint32_t *indices,
                                uint32_t index_count, ObsSurface surface);
