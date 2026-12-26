/// world_shape — the shapes everything melts into, as things the editor can point at, add and stretch
#pragma once
#include "renderer.h"
#include <stdbool.h>

/// Public interface

/* The shape of the scene that a ray meets first in the world that is shown, up
 * to `most` metres. A hollow counts where its wall is, and what was thrown or
 * dug since belongs to what it is nearest to. -1 for none; `distance` is then
 * where something is in the way, or `most`. */
int obs_world_shape_under(const float from[3], const float way[3], float most, float *distance);

/* Puts one where the view meets the world, or a few metres ahead, and selects
 * it. SDF_TYPE_* and SDF_OP_*. -1 when no such world is shown. */
int obs_world_shape_add(int type, int operation);

/* `size` stretched by a factor for each of its own axes. */
void obs_world_shape_stretch(int type, const float size[4], const float by[3], float out[4]);
/* Half of what it fills around its middle, false for what has no end. */
bool obs_world_shape_extent(const SdfPrimitive *shape, float half[3]);
