/// shading_rate — light worked out finely only where the eye would notice
/// Outlines keep every sample. A tile that showed little contrast a frame ago is
/// lit once for two or four pixels, and a governor moves what counts as little so
/// that a frame takes no longer than the screen waits for it.
#pragma once
#include "context.h"
#include <stdbool.h>

/// Settings

typedef struct {
  bool on;
  float milliseconds; /* what the GPU may take for a frame; 0 leaves the threshold alone */
  float least, most;  /* threshold, between neighbours of 0..1 */
} ObsShadingRateSettings;
extern ObsShadingRateSettings obsShadingRate;

typedef struct { float gpu_ms, threshold; } ObsShadingRateNow;
ObsShadingRateNow obs_shading_rate_now(void);

/// Renderer hooks

/* Before the device: what it can do. The result is chained into its features. */
void *obs_shading_rate_features(VulkanContext *ctx, void *next);
void obs_shading_rate_create(VulkanContext *ctx);
void obs_shading_rate_destroy(VulkanContext *ctx);

/* Every pipeline used under the attachment carries the flags; those whose light
 * may be coarse also this state. */
VkPipelineCreateFlags obs_shading_rate_flags(const VulkanContext *ctx);
const void *obs_shading_rate_state(const VulkanContext *ctx, const void *next);

/* From the last frame of this window; NULL for every pixel by itself. The result
 * is chained into VkRenderingInfo and stays valid until the next call. */
const void *obs_shading_rate_prepare(VulkanContext *ctx, ObsWindow *w, VkCommandBuffer cmd, VkImageView last);
/* The same again, for later passes of this frame. */
const void *obs_shading_rate_attachment(void);
void obs_shading_rate_clock(VulkanContext *ctx, VkCommandBuffer cmd, bool end);
