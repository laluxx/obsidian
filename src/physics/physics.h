/// physics — physics subsystem
#pragma once
#include "renderer.h"
#include "surface.h"

/// Public interface

void physics_init(void);
void physics_cleanup(void);
void physics_step(float dt);
bool physics_is_initialized(void);
bool physics_rebuild_mesh(Mesh* m);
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
/* What a dynamic mesh is made of, for feet and falling things. */
bool physics_mesh_set_surface(Mesh *mesh, ObsSurface surface);
bool physics_point_overlap_count(const float point[3], uint64_t *count);

/* Level geometry without a render mesh. Bodies live until physics_cleanup().
 * rotation is an xyzw quaternion or NULL. Mesh vertices are in world space. */
bool physics_static_box_create(const float center[3],
                               const float half_extent[3],
                               const float rotation[4], ObsSurface surface);
/* The same box, but fixed to a mesh: it follows edits and is deleted with it. */
bool physics_mesh_attach_box(Mesh *mesh, const float half_extent[3],
                             ObsSurface surface);
bool physics_static_mesh_create(const float (*vertices)[3],
                                uint32_t vertex_count, const uint32_t *indices,
                                uint32_t index_count, ObsSurface surface);
