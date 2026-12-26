/// gpu_util — small Vulkan helpers for self-contained render features
#pragma once
#include "context.h"
#include "gpu_profile.h"

/// Public interface

/* All helpers report failure instead of exiting; outputs stay VK_NULL_HANDLE. */
/* Times what is recorded between endpoint 0 and 1. */
void obs_gpu_stage(VulkanContext *ctx, VkCommandBuffer cmd, ObsGpuProfileStage stage, uint32_t endpoint);

typedef struct {
  VkBuffer buffer;
  VkDeviceMemory memory;
  VkDeviceAddress address;
  void *mapped;
} ObsGpuBuffer;

typedef struct {
  VkImage image;
  VkDeviceMemory memory;
  VkImageView view;
} ObsGpuImage;

/* Host-visible, persistently mapped, addressable from shaders. */
bool obs_gpu_buffer_create(VulkanContext *ctx, VkDeviceSize size,
                           ObsGpuBuffer *out);
/* Only the GPU can reach it, at full speed; `mapped` is NULL. */
bool obs_gpu_buffer_create_local(VulkanContext *ctx, VkDeviceSize size,
                                 ObsGpuBuffer *out);
void obs_gpu_buffer_destroy(VulkanContext *ctx, ObsGpuBuffer *buffer);

/* Uploads a sampled RGBA16F volume synchronously (load-time use only). */
bool obs_gpu_volume_create(VulkanContext *ctx, const uint32_t size[3],
                           const float *rgba, ObsGpuImage *out);
/* The same, empty and of any format, for shaders to fill. */
bool obs_gpu_volume_target_create(VulkanContext *ctx, const uint32_t size[3],
                                  VkFormat format, VkImageUsageFlags usage,
                                  ObsGpuImage *out);
/* A 2D render target; `view` covers its first mip level. */
bool obs_gpu_target_create(VulkanContext *ctx, VkExtent2D size, uint32_t mips,
                           VkFormat format, VkImageUsageFlags usage,
                           ObsGpuImage *out);
/* The same with several layers; `view` covers all of them and every mip. */
bool obs_gpu_array_create(VulkanContext *ctx, VkExtent2D size, uint32_t mips,
                          uint32_t layers, VkFormat format,
                          VkImageUsageFlags usage, ObsGpuImage *out);
bool obs_gpu_layer_view_create(VulkanContext *ctx, VkImage image,
                               VkFormat format, uint32_t mip, uint32_t first,
                               uint32_t layers, VkImageView *out);
bool obs_gpu_view_create(VulkanContext *ctx, VkImage image, VkFormat format,
                         uint32_t mip, VkImageView *out);
void obs_gpu_image_destroy(VulkanContext *ctx, ObsGpuImage *image);

VkShaderModule obs_gpu_shader(VulkanContext *ctx, const unsigned char *code,
                              size_t size);

/* Fixed state shared by feature pipelines: dynamic viewport/scissor, no
 * culling. */
typedef struct {
  const VkPipelineShaderStageCreateInfo *stages;
  uint32_t stage_count;
  VkPipelineLayout layout;
  bool depth; /* false renders colour only, without a depth attachment */
  bool behind; /* with depth: hidden by what is nearer, but hides nothing */
  bool mute;   /* depth only: the colour stays as it is */
  bool again;  /* what is as near as the depth so far still counts */
  bool blend; /* source alpha over destination */
  bool add;   /* source plus destination */
  bool coarse; /* may be lit once for several pixels */
  bool lines; /* triangles as their edges */
  VkFormat color;                /* 0 is the scene format */
  VkSampleCountFlagBits samples; /* 0 is the scene sample count */
  const char *name;
} ObsGpuPipelineDesc;
VkPipeline obs_gpu_pipeline_create(VulkanContext *ctx,
                                   const ObsGpuPipelineDesc *desc);
VkPipeline obs_gpu_compute_create(VulkanContext *ctx, VkPipelineLayout layout,
                                  const unsigned char *code, size_t size,
                                  const char *name);
