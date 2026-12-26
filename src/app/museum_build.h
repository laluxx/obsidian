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
  OBS_FINISH_MOSAIC,  /* small glazed tiles, as in baths */
  OBS_FINISH_SAND,    /* rippled by wind */
  OBS_FINISH_CONCRETE, /* cast against boards that lay flat */
  OBS_FINISH_TERRAZZO, /* chips of stone, ground smooth */
  OBS_FINISH_MARBLE,   /* clouded and veined; alabaster too */
  OBS_FINISH_COUNT
} ObsFinish;

void obs_build_finishes(void); /* once, before any box */

/* A mesh with neutral material fields; fill in counts, bounds and colour. */
Mesh obs_build_mesh_defaults(void);

/* Its maps, for a mesh with texture coordinates two metres to the tile. */
void obs_build_dress(Mesh *mesh, ObsFinish finish);

/* Visible only. rotation may be NULL. Returns the scene mesh index, or
 * SIZE_MAX. Boxes stay aligned to one world-wide texture grid. */
size_t obs_build_box(const float center[3], const float size[3],
                     const float rotation[4], const float color[3],
                     float roughness, ObsFinish finish);
/* Turned from a closed line of {radius, height}, up the outside and down the
 * inside, around the y axis at the origin. Corners up to 40 degrees are round. */
size_t obs_build_lathe(const float (*line)[2], size_t count, uint32_t around);
/* Flat triangles, three points each, counterclockwise from outside. */
/* Many boxes of one kind as a single mesh: rows of books, gravel, stars. */
typedef struct { float center[3], size[3], color[3]; } ObsCrate;
size_t obs_build_crates(const char *name, const ObsCrate *crates, size_t count, float roughness);
size_t obs_build_triangles(const char *name, const float (*points)[3], size_t count, const float color[3],
                           float roughness);
/* A convex outline in x and z, counterclockwise with z drawn upwards, standing
 * `tall` on y = 0. */
size_t obs_build_prism(const float (*outline)[2], size_t count, float tall, const float color[3], float roughness);
/* A ball around the origin of its mesh, placed. */
size_t obs_build_ball(const float at[3], float radius, const float color[3], float roughness);
/* Lets a mesh shine; harmless for SIZE_MAX. Returns it. */
size_t obs_build_glow(size_t mesh, const float color[3], float strength);
/* Lacquer over it, how far it is brushed along its grain, and how much light
 * from behind comes through; each 0..1. Harmless for SIZE_MAX. Returns it. */
size_t obs_build_layers(size_t mesh, float lacquer, float brushed, float translucent);
/* Grains lying flat on a square `side` metres wide from `at`, as `lies` says in
 * 0..1: [figures + 1][count][2], the first as they lie when every one of the
 * `figures` weights is 0. The weights are read from the mesh's morph_data. */
size_t obs_build_grains(const float (*lies)[2], size_t count, size_t figures, const float at[3], float side,
                        float size, const float *weights);
/* The same later, when it changes; only then is anything sent. */
void obs_build_shine(size_t mesh, const float color[3], float strength);
/* Moves something that is only seen. */
void obs_build_move(size_t mesh, mat4 model);
/* Letters `tall` metres high, centred, in the plane z = 0 of `frame`. */
size_t obs_build_text(const char *text, mat4 frame, float tall, const float color[3], float glow);
/* Seen, stood on, heard, and casting shade. */
size_t obs_build_solid(const float min[3], const float max[3],
                       const float color[3], float roughness, ObsFinish finish,
                       ObsSurface surface);
/* Boxes added from now on return this much less light in the bake: 0 all of it,
 * 1 none, for rooms that stay dark whatever the hour. */
void obs_build_dim(float dim);
/* Shades and muffles, without being drawn or touched. */
void obs_build_occluder(const float min[3], const float max[3],
                        const float color[3], ObsSurface surface);
/* Hands every solid so far to the acoustic model. */
void obs_build_acoustics(void);

/// Interior light

/* Bakes ambient light for several suns and places, reusing results cached on
 * disk. The first is ready on return; a worker thread prepares the others. */
bool obs_build_ambient(const ObsSkyGrid *grids, const ObsSkyLight *lights,
                       size_t count);
/* Shows one bake, in slot 0 for the house and 1 for the hall beside it. False
 * while it is still being prepared: ask again. */
bool obs_build_ambient_show(size_t index, uint32_t slot);
void obs_build_shutdown(void);

/// Export

/* Which finish a mesh wears, by its colour map. */
ObsFinish obs_build_finish_of(const Mesh *mesh);
/* Writes boxes and lighting grid as JSON members and, into `dir`, the bakes as
 * light.f16 (visibility once, then every bounce) and the tiles of every finish
 * as finishes.rgba (colour, normal, roughness). */
bool obs_build_export(FILE *json, const char *dir);
