/// museum_rain — drops that fall where the sky is open, and are heard to land
#pragma once
#include "spray.h"
#include <stdbool.h>

/// Public interface

/* mm an hour. Both fade to their new value. */
void obs_museum_rain_set(float rate);
float obs_museum_rain_wanted(void);
float obs_museum_rain_now(void);
/* Lets drops go above wherever one is, down to roof, ground or water. `over`
 * is one more place to keep raining on {min x, z, max x, z}, or NULL. */
void obs_museum_rain_update(const float around[3], const float over[4], float dt);
/* A drop has landed on `on`, -1 for water: it is heard, and splashes. */
void obs_museum_rain_landed(const ObsDrop *drop, int on);
void obs_museum_rain_clear(void);
