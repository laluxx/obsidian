/// grass — GPU-generated blades over a height grid
#pragma once
#include "context.h"
#include <cglm/cglm.h>

/// Public interface

/* Blades exist only on the GPU: a task shader culls patches and picks their
 * density, a mesh shader grows, bends and animates each blade. */
typedef struct {
  float origin[2];      /* world x, z of the first grid sample */
  float cell;           /* metres between samples */
  uint32_t nx, nz;      /* samples per side, at least 2 */
  const float *heights; /* nx * nz ground heights, x fastest */
  const float *cover;   /* nx * nz growth 0..1; also scales blade height */
  float blade_height;
  float blade_width;
  /* Linear colours of a blade's foot, middle and tip; all black is meadow green. */
  float foot[3], middle[3], tip[3];
} ObsGrassField;

extern bool grassEnabled;

/* Copies the grid. Waits for the GPU, so call it while loading. */
bool obs_grass_set_field(VulkanContext *ctx, const ObsGrassField *field);
/* direction is world x, z; strength 0 (still) .. 1 (gale). */
void obs_grass_set_wind(float direction_x, float direction_z, float strength);
/* Blades lean away from this sphere; radius 0 disables it. */
void obs_grass_set_visitor(const vec3 position, float radius);
void obs_grass_advance(float delta_time);

/// Renderer hooks

void obs_grass_pipeline_create(VulkanContext *ctx);
void obs_grass_pipeline_destroy(VulkanContext *ctx);
void obs_grass_draw(VulkanContext *ctx, VkCommandBuffer cmd, uint32_t view);
void obs_grass_shutdown(VulkanContext *ctx);
