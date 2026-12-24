/// sky_volume_gpu — publishes a baked sky volume to the lighting descriptors
#include "sky_volume_gpu.h"
#include "gpu_util.h"
#include "renderer.h"
#include "vulkan_setup.h"
#include <string.h>

static ObsGpuImage s_visibility, s_bounce;
static VkSampler s_sampler;

void obs_sky_volume_clear(VulkanContext *ctx) {
  memset(CTX_LIGHTING(ctx)->skyVolumeMin, 0, sizeof(vec4));
  if (!s_visibility.image && !s_bounce.image)
    return;
  vkDeviceWaitIdle(ctx->device);
  obs_gpu_image_destroy(ctx, &s_visibility);
  obs_gpu_image_destroy(ctx, &s_bounce);
}

void obs_sky_volume_shutdown(VulkanContext *ctx) {
  obs_sky_volume_clear(ctx);
  if (s_sampler)
    vkDestroySampler(ctx->device, s_sampler, NULL);
  s_sampler = VK_NULL_HANDLE;
}

bool obs_sky_volume_upload(VulkanContext *ctx, const ObsSkyGrid *grid,
                           const float *visibility, const float *bounce) {
  if (!grid || !visibility || !bounce)
    return false;
  if (!s_sampler) {
    const VkSamplerCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    if (vkCreateSampler(ctx->device, &info, NULL, &s_sampler) != VK_SUCCESS)
      return false;
  }
  ObsGpuImage images[2];
  if (!obs_gpu_volume_create(ctx, grid->size, visibility, &images[0]))
    return false;
  if (!obs_gpu_volume_create(ctx, grid->size, bounce, &images[1])) {
    obs_gpu_image_destroy(ctx, &images[0]);
    return false;
  }
  obs_sky_volume_clear(ctx);
  vkDeviceWaitIdle(ctx->device);
  s_visibility = images[0];
  s_bounce = images[1];
  for (uint32_t f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f)
    for (uint32_t i = 0; i < 2; ++i) {
      const VkDescriptorImageInfo image = {
          s_sampler, images[i].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
      const VkWriteDescriptorSet write = {
          .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
          .dstSet = ctx->lightingSets[f],
          .dstBinding = 9 + i,
          .descriptorCount = 1,
          .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
          .pImageInfo = &image};
      vkUpdateDescriptorSets(ctx->device, 1, &write, 0, NULL);
    }
  /* Texel centres are the probes, so the box starts half a cell earlier. */
  LightingData *data = CTX_LIGHTING(ctx);
  for (int a = 0; a < 3; ++a) {
    data->skyVolumeMin[a] = grid->origin[a] - 0.5f * grid->cell;
    data->skyVolumeSize[a] = (float)grid->size[a] * grid->cell;
  }
  data->skyVolumeMin[3] = 1.0f;
  data->skyVolumeSize[3] = grid->cell;
  return true;
}
