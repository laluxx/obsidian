/// sky_volume_gpu — publishes a baked sky volume to the lighting descriptors
#pragma once
#include "context.h"
#include "sky_volume.h"

/// Public interface

/* Where both hold a point the second counts: a coarser one for a great hall, say,
 * beside the fine one of the house it belongs to. */
#define OBS_SKY_SLOTS 2u
/* Waits for the GPU; load-time only. Replaces any previous volume in the slot. */
bool obs_sky_volume_upload(VulkanContext *ctx, uint32_t slot, const ObsSkyGrid *grid,
                           const float *visibility, const float *bounce);
void obs_sky_volume_clear(VulkanContext *ctx, uint32_t slot);
void obs_sky_volume_shutdown(VulkanContext *ctx);
