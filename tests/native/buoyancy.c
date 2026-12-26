/// buoyancy — bodies of the real physics world on a real pool, no renderer
#include "buoyancy.h"
#include "physics.h"
#include "scene.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Mesh thing(float x, float half, float density, bool round) {
  Mesh m = {.visible = true, .collider_type = round ? 2 : 1, .friction = 0.5f};
  m.aabbMin[0] = m.aabbMin[1] = m.aabbMin[2] = -half;
  m.aabbMax[0] = m.aabbMax[1] = m.aabbMax[2] = half;
  m.mass = density * (round ? 4.18879f : 8.0f) * half * half * half;
  glm_translate_make(m.model, (vec3){x, 0.6f, 0});
  glm_mat4_copy(m.model, m.local_transform);
  return m;
}

int main(void) {
  physics_init();
  enum { NOTHING, BEACH_BALL, WOOD, STONE, COUNT }; /* an unset editor holds the first */
  Mesh meshes[COUNT] = {{0}, thing(-1.5f, 0.26f, 8.0f, true), thing(0, 0.2f, 600.0f, false),
                        thing(1.5f, 0.12f, 2600.0f, true)};
  Scene s = {0};
  s.meshes.items = meshes;
  s.meshes.count = s.meshes.capacity = COUNT;
  scene = &s;
  assert(physics_static_box_create((float[]){0, -1.5f, 0}, (float[]){4, 0.5f, 4}, NULL,
                                   OBS_SURFACE_STONE));
  for (int i = BEACH_BALL; i < COUNT; ++i)
    physics_rebuild_mesh(&meshes[i]);
  ObsPool *pool = obs_pool_open(&(ObsPoolDesc){.min = {-4, -4}, .max = {4, 4}, .level = 0,
                                               .depth = 1.0f, .columns = 128, .rows = 128});
  assert(pool);

  /* Each breaks the surface once, and loudest for the fastest. */
  size_t heard = 0;
  double most = 0;
  const float dt = 1 / 60.0f;
  for (int i = 0; i < 60 * 40; ++i) {
    ObsSplash splash[8];
    const size_t n = obs_buoyancy_step(&pool, 1, dt, splash, 8);
    for (size_t k = 0; k < n; ++k) {
      assert(splash[k].mesh < COUNT && splash[k].pool == 0 && splash[k].speed > 0);
      heard += splash[k].speed > 1.0f;
    }
    obs_pool_step(pool, dt);
    physics_step(dt);
    if (i == 60 * 3)
      most = obs_pool_energy(pool);
    for (int k = BEACH_BALL; k < COUNT; ++k)
      assert(isfinite(meshes[k].model[3][1]) && meshes[k].model[3][1] < 1.5f);
  }
  fprintf(stderr, "heard %zu, energy %g then %g, heights %g %g %g\n", heard, most, obs_pool_energy(pool), (double)meshes[1].model[3][1], (double)meshes[2].model[3][1], (double)meshes[3].model[3][1]);
  assert(heard >= STONE && heard <= 2 * STONE);
  /* Nothing pumps itself up: the water calms down, however light they are. */
  assert(obs_pool_energy(pool) < 0.25 * most);
  /* Archimedes: a ball of next to nothing sits on top, wood swims, stone lies. */
  assert(meshes[BEACH_BALL].model[3][1] > 0.18f && meshes[BEACH_BALL].model[3][1] < 0.28f);
  assert(fabsf(meshes[WOOD].model[3][1] + 0.2f * (2 * 0.6f - 1)) < 0.03f);
  assert(fabsf(meshes[STONE].model[3][1] + 0.88f) < 0.03f);

  obs_buoyancy_reset();
  assert(obs_buoyancy_step(NULL, 0, dt, NULL, 0) == 0);
  obs_pool_close(pool);
  scene = NULL;
  physics_cleanup();
  puts("ok: buoyancy");
  return 0;
}
