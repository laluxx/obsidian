/// water — pools and seas: waves, light through them, and the view from below
#pragma once
#include "context.h"
#include "pool.h"

/// What the water is like

typedef struct {
  float absorb[3];  /* how fast each colour is lost, 1/m */
  float scatter[3]; /* the colour it glows with where light gets lost */
  float murk;       /* 1/m; clear 0.02, a harbour 0.5 */
  float roughness;  /* of the surface below what waves show */
  float ripples;    /* 0..1: small wind waves on a pool */
  float foam;       /* 0 none, 1 as it comes */
  float rain;       /* 0 dry, 1 a downpour: rings all over a pool */
} ObsWaterLook;
#define OBS_WATER_CLEAR                                                        \
  ((ObsWaterLook){.absorb = {0.35f, 0.07f, 0.045f},                            \
                  .scatter = {0.03f, 0.16f, 0.20f},                            \
                  .murk = 0.03f, .roughness = 0.02f, .ripples = 0.12f, .foam = 1.0f})
#define OBS_WATER_SEA                                                          \
  ((ObsWaterLook){.absorb = {0.42f, 0.075f, 0.055f},                           \
                  .scatter = {0.015f, 0.15f, 0.19f},                           \
                  .murk = 0.09f, .roughness = 0.03f, .foam = 1.0f})

extern bool waterEnabled;

/// Pools

/* Draws `pool` until it is removed; the look may be changed at any time.
 * Returns -1 when there are already OBS_WATER_POOLS. */
#define OBS_WATER_POOLS 7
int obs_water_add_pool(ObsPool *pool, const ObsWaterLook *look);
void obs_water_remove_pool(int id);
/* Walls (min x z, max x z) that the light it throws up does not pass. */
void obs_water_set_room(int id, const float room[4]);
ObsWaterLook *obs_water_look(int id); /* NULL if there is none */
/* Of the pool closest to a point, or of the sea when there is one. */
ObsWaterLook *obs_water_look_near(const float point[3]);

/* Water falling freely from a lip: `way` is where it is thrown, x and z in m/s.
 * Drawn until litres is 0. */
#define OBS_WATER_FALLS 4
typedef struct {
  float from[3], way[2];
  float width;  /* of the lip, across the way it goes */
  float litres; /* a second */
  float floor;  /* height it lands at */
} ObsWaterFall;
void obs_water_set_fall(int slot, const ObsWaterFall *fall);

/// Sea

typedef struct {
  float level;      /* height of the still surface */
  float wind;       /* m/s at ten metres: 2 is calm, 8 a breeze, 18 a gale */
  float toward[2];  /* x, z it blows to */
  float fetch;      /* metres of open water upwind; 0 is 60 km */
  float choppiness; /* how sharp the crests are; 0 is 1.1 */
  float height;     /* scales the waves; 0 is 1 */
  ObsWaterLook look;
} ObsSea;
/* NULL takes it away. Cheap to call again: the spectrum is only made anew when
 * wind or fetch changed. */
void obs_water_set_sea(const ObsSea *sea);
const ObsSea *obs_water_sea(void); /* NULL if there is none */
/* Heights of the ground under the sea, x fastest; waves shrink and break over
 * shallows. Copied. NULL is deep everywhere. */
bool obs_water_set_bed(VulkanContext *ctx, const float *heights, uint32_t nx,
                       uint32_t nz, const float origin[2], float cell);
/* The height of the sea at a place, from its largest waves; for swimmers,
 * boats and ears. Its level where there is none is -infinity. */
float obs_water_sea_height(float x, float z);

/* How far a wave at x, z is falling over, 0..1, and the depth there: true where
 * it throws spray. */
bool obs_water_breaker(float x, float z, float *roll, float *deep);

/// Everywhere

/* Metres the point is under some water's surface; negative above it. `pool`
 * (may be NULL) gets the pool's id, or -1 for the sea. */
float obs_water_depth_at(const float point[3], int *pool);
/* Once a frame; steps no pools, those belong to whoever opened them. */
void obs_water_advance(float seconds);
/* Every pool, fall and tank, and the walls a pool throws light on, is asked for
 * in the depth of each frame; what stood behind something is neither simulated
 * nor drawn two frames on. `ask` before the scene is rendered, `watch` at its end. */
void obs_water_ask(VulkanContext *ctx, VkCommandBuffer cmd);
void obs_water_watch(VulkanContext *ctx, VkCommandBuffer cmd);
typedef struct { uint32_t asked, hidden; } ObsWaterSight; /* of the last answer, counted */
ObsWaterSight obs_water_sight(void);

/// Renderer hooks

void obs_water_pipeline_create(VulkanContext *ctx);
void obs_water_pipeline_destroy(VulkanContext *ctx);
/* After the opaque scene is resolved, before glass. */
void obs_water_record(VulkanContext *ctx, ObsWindow *w, VkCommandBuffer cmd);
void obs_water_shutdown(VulkanContext *ctx);
