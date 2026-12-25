/// museum_build — boxes, finishes and lighting volume of the museum building
#pragma once
#include "physics.h"
#include "sky_volume.h"
#include "surface.h"
#include <cglm/cglm.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/// Public interface

/* Procedural tiling finishes, two metres to the tile. */
typedef enum {
  OBS_FINISH_PLAIN,
  OBS_FINISH_PLASTER,
  OBS_FINISH_TILE,    /* polished concrete with joints */
  OBS_FINISH_WOOD,
  OBS_FINISH_CARPET,
  OBS_FINISH_GRAVEL,
  OBS_FINISH_STEEL,   /* brushed */
  OBS_FINISH_COUNT
} ObsFinish;

void obs_build_finishes(void); /* once, before any box */

/* A mesh with neutral material fields; fill in counts, bounds and colour. */
Mesh obs_build_mesh_defaults(void);

/* Visible only. rotation may be NULL. Returns the scene mesh index, or
 * SIZE_MAX. Boxes stay aligned to one world-wide texture grid. */
size_t obs_build_box(const float center[3], const float size[3],
                     const float rotation[4], const float color[3],
                     float roughness, ObsFinish finish);
/* Turned from a closed line of {radius, height}, up the outside and down the
 * inside, around the y axis at the origin. Corners up to 40 degrees are round. */
size_t obs_build_lathe(const float (*line)[2], size_t count, uint32_t around);
/* Seen, stood on, heard, and casting shade. */
size_t obs_build_solid(const float min[3], const float max[3],
                       const float color[3], float roughness, ObsFinish finish,
                       ObsSurface surface);
/* Shades and muffles, without being drawn or touched. */
void obs_build_occluder(const float min[3], const float max[3],
                        const float color[3], ObsSurface surface);
/* Hands every solid so far to the acoustic model. */
void obs_build_acoustics(void);

/// Interior light

/* Bakes ambient light for several suns, reusing results cached on disk. The
 * first is ready on return; a worker thread prepares the others. */
bool obs_build_ambient(const ObsSkyGrid *grid, const ObsSkyLight *lights,
                       size_t count);
/* Shows one bake. False while it is still being prepared: ask again. */
bool obs_build_ambient_show(size_t index);
void obs_build_shutdown(void);

/// Export

/* Which finish a mesh wears, by its colour map. */
ObsFinish obs_build_finish_of(const Mesh *mesh);
/* Writes boxes and lighting grid as JSON members and, into `dir`, the bakes as
 * light.f16 (visibility once, then every bounce) and the tiles of every finish
 * as finishes.rgba (colour, normal, roughness). */
bool obs_build_export(FILE *json, const char *dir);
