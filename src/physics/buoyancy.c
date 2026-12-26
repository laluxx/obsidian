/// buoyancy — everything loose in the scene, floating, sinking and splashing
#include "buoyancy.h"
#include "physics.h"
#include "scene.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static float *s_sunk; /* of each mesh, at the last step */
static size_t s_room;

void obs_buoyancy_reset(void) {
  if (s_sunk)
    memset(s_sunk, 0, s_room * sizeof(*s_sunk));
}

/* Its box as the world has it: axes without scale, half sizes with it. */
static bool shape_of(const Mesh *m, ObsPoolBody *b) {
  for (int a = 0; a < 3; ++a) {
    const float scale = glm_vec3_norm((float *)m->model[a]);
    if (!(scale > 1.0e-5f))
      return false;
    b->half[a] = 0.5f * (m->aabbMax[a] - m->aabbMin[a]) * scale;
    for (int k = 0; k < 3; ++k)
      b->axis[a][k] = m->model[a][k] / scale;
  }
  vec4 middle = {0, 0, 0, 1}, at;
  for (int a = 0; a < 3; ++a)
    middle[a] = 0.5f * (m->aabbMax[a] + m->aabbMin[a]);
  glm_mat4_mulv((vec4 *)m->model, middle, at);
  glm_vec3_copy(at, b->position);
  b->round = m->collider_type == 2;
  if (b->round)
    b->half[0] = b->half[1] = b->half[2] = fmaxf(b->half[0], fmaxf(b->half[1], b->half[2]));
  return b->half[0] * b->half[1] * b->half[2] > 1.0e-9f;
}

size_t obs_buoyancy_step(ObsPool *const *pools, int count, float dt, ObsSplash *splashes,
                         size_t most) {
  size_t heard = 0;
  if (!scene || !(dt > 0) || count <= 0)
    return 0;
  if (scene->meshes.count > s_room) {
    const size_t room = scene->meshes.count + scene->meshes.count / 2 + 64;
    float *grown = realloc(s_sunk, room * sizeof(*grown));
    if (!grown)
      return 0;
    memset(grown + s_room, 0, (room - s_room) * sizeof(*grown));
    s_sunk = grown;
    s_room = room;
  }
  for (size_t i = 0; i < scene->meshes.count; ++i) {
    Mesh *m = &scene->meshes.items[i];
    if (!(m->mass > 0) || !m->visible || !physics_mesh_has_body(m) || !physics_mesh_is_present(m))
      continue;
    ObsPool *pool = NULL;
    int which = 0;
    for (; which < count; ++which)
      if (pools[which] && obs_pool_over(pools[which], m->model[3][0], m->model[3][2])) {
        pool = pools[which];
        break;
      }
    if (!pool) {
      s_sunk[i] = 0;
      continue;
    }
    ObsPoolBody b = {.mass = m->mass};
    bool awake = false;
    if (!shape_of(m, &b) || !physics_mesh_is_active(m, &awake))
      continue;
    if (!awake) {
      /* What lies on the bed may sleep; what floats goes with the waves. */
      if (s_sunk[i] <= 0.02f || s_sunk[i] >= 0.98f ||
          fabsf(obs_pool_height(pool, b.position[0], b.position[2]) -
                obs_pool_desc(pool)->level) < 0.004f)
        continue;
      (void)physics_mesh_set_active(m, true);
    }
    if (!physics_mesh_get_velocity(m, false, b.velocity) ||
        !physics_mesh_get_velocity(m, true, b.spin))
      continue;
    const float volume = b.round ? 4.18879f * b.half[0] * b.half[0] * b.half[0]
                                 : 8.0f * b.half[0] * b.half[1] * b.half[2];
    const ObsPoolLift lift = obs_pool_carry(pool, &b, s_sunk[i], dt);
    s_sunk[i] = lift.sunk;
    if (lift.sunk > 0) {
      /* To speed up it must speed up water around it too, half its own volume
       * for a ball. Without that a light thing would be flung about for ever. */
      const float share = m->mass / (m->mass + 500.0f * volume * lift.sunk);
      float gravity[3], push[3], twist[3];
      physics_get_gravity(gravity);
      for (int a = 0; a < 3; ++a) {
        const float weight = m->mass * gravity[a];
        push[a] = ((lift.force[a] + weight) * share - weight) * dt;
        twist[a] = lift.torque[a] * share * dt;
      }
      (void)physics_mesh_apply(m, 1, push);
      (void)physics_mesh_apply(m, 3, twist);
    }
    if (lift.entry > 0 && heard < most)
      splashes[heard++] = (ObsSplash){.mesh = i, .pool = which,
                                      .at = {b.position[0], obs_pool_desc(pool)->level, b.position[2]},
                                      .radius = cbrtf(volume / 4.18879f),
                                      .density = m->mass / volume, .speed = lift.entry};
  }
  return heard;
}
