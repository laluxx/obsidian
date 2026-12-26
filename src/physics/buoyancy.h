/// buoyancy — everything loose in the scene, floating, sinking and splashing
#pragma once
#include "pool.h"
#include <stddef.h>

/* Something broke the surface. */
typedef struct {
  size_t mesh;
  int pool;       /* index into what obs_buoyancy_step was given */
  float at[3];
  float radius, density, speed;
} ObsSplash;

/* Every dynamic mesh over one of the pools is lifted, slowed and rocked by it,
 * and moves it in turn. Call before physics_step; the pools are not stepped.
 * Splashes since the last call are written, at most `most`. Owner thread. */
size_t obs_buoyancy_step(ObsPool *const *pools, int count, float seconds,
                         ObsSplash *splashes, size_t most);
void obs_buoyancy_reset(void); /* meshes were added, removed or renumbered */
