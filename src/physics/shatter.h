/// shatter — things that break under a blow or a weight, and are mended again
#pragma once
#include "acoustics.h"
#include "scene.h"
#include <stdbool.h>
#include <stddef.h>

/* A mesh breaks when its `toughness`, in joules, is above 0 and something hits
 * it harder, or when more lies on it than so tough a thing can carry. Everything
 * else is invincible, however big and fast the ball. */

/// Public interface

/* What a mesh is made of and how big it is, by its looks and its body. */
ObsBody obs_shatter_body(const Mesh *mesh);
/* Cuts the pieces now rather than at the first blow. Every mesh with the same
 * geometry shares them. */
bool obs_shatter_prepare(size_t mesh, uint32_t pieces);

/* Breaks it now. `blow` is a velocity that is passed on around `at`, in m/s;
 * either may be NULL. False when it is broken already, or cannot be cut. */
bool obs_shatter(size_t mesh, const float at[3], const float blow[3]);
/* Presses on it with so many newtons; true when that was too much. */
bool obs_shatter_press(size_t mesh, float newtons);
/* In one piece again, where it was. Its shards are put away. */
bool obs_shatter_mend(size_t mesh);

/* After each physics_step(): breaks whatever was hit or loaded too hard. */
void obs_shatter_update(void);

#define OBS_SHATTER_HEARD 10
typedef struct {
  float at[3];
  float energy;    /* J it was broken with, */
  float toughness; /* and that it would have taken */
  ObsBody whole;
  ObsBody pieces[OBS_SHATTER_HEARD]; /* the largest */
  uint32_t count, all;
} ObsShatterEvent;
/* What broke since, oldest first. */
bool obs_shatter_poll(ObsShatterEvent *event);
void obs_shatter_shutdown(void);
