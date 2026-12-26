/// field_gpu — the SDF world on the GPU: a sparse, nested grid of distances, kept up to date and drawn
#pragma once
#include "context.h"
#include "field.h"

/// Public interface

/* What is shown instead of light. */
typedef enum {
  OBS_FIELD_VIEW_LIT,
  OBS_FIELD_VIEW_BRICKS, /* each in a colour of its own */
  OBS_FIELD_VIEW_LEVELS, /* how fine the grid is there */
  OBS_FIELD_VIEW_FRESH,  /* what was made anew just now */
  OBS_FIELD_VIEW_STEPS,  /* how often a ray had to ask */
  OBS_FIELD_VIEW_SLOPES,
  OBS_FIELD_VIEW_DISTANCE,
  OBS_FIELD_VIEW_COUNT
} ObsFieldView3D;

/* Each frame in which it may be seen; NULL for never mind. The field has to
 * live until the next call. */
void obs_field_gpu_show(const ObsField *field, const float eye[3]);
void obs_field_gpu_look(ObsFieldView3D view, bool wires);
/* The view is seen up to `radius` metres; beyond, still the one before. */
void obs_field_gpu_sweep(ObsFieldView3D before, float radius);
const ObsField *obs_field_gpu_shown(void); /* or NULL */
/* A coat of clear lacquer over everything, 0..1. */
void obs_field_gpu_gloss(float gloss);

typedef struct {
  uint32_t bricks, room;  /* in use, and there could be */
  uint32_t blocks;        /* looked at again this frame, of 4 x 4 x 4 bricks */
  uint32_t lost;          /* bricks there was no room for */
  uint64_t bytes;
  bool shown;
} ObsFieldGpuStats;
void obs_field_gpu_stats(ObsFieldGpuStats *stats);

/* Asks the shaders for distance and colour at points, and waits: for tests.
 * In: x y z and how fine; out: colour and distance, glow and roughness. */
bool obs_field_gpu_probe(VulkanContext *ctx, const ObsField *field, float (*points)[4], uint32_t count, float (*answers)[8]);

/* Reads the brick map back and waits, also for tests: cells whose brick is not
 * theirs, bricks that belong to no cell or to two, and places where the surface
 * runs through a cell without one. All of them ought to be 0. */
typedef struct { uint32_t checked, foreign, astray, missing, idle; } ObsFieldGpuFaults;
bool obs_field_gpu_check(VulkanContext *ctx, ObsFieldGpuFaults *faults);

/// Renderer hooks

void obs_field_gpu_pipeline_create(VulkanContext *ctx);
void obs_field_gpu_pipeline_destroy(VulkanContext *ctx);
void obs_field_gpu_shutdown(VulkanContext *ctx);
void obs_field_gpu_update(VulkanContext *ctx, VkCommandBuffer cmd); /* outside rendering */
/* First its depth, along with everything else's; then the light on it. */
void obs_field_gpu_draw(VulkanContext *ctx, VkCommandBuffer cmd, uint32_t view, bool depth);
