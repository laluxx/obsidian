/// sky_volume_gpu — publishes a baked sky volume to the lighting descriptors
#pragma once
#include "context.h"
#include "sky_volume.h"

/// Public interface

/* Waits for the GPU; load-time only. Replaces any previous volume. */
bool obs_sky_volume_upload(VulkanContext *ctx, const ObsSkyGrid *grid,
                           const float *visibility, const float *bounce);
void obs_sky_volume_clear(VulkanContext *ctx);
void obs_sky_volume_shutdown(VulkanContext *ctx);
