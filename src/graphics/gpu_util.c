/// gpu_util — small Vulkan helpers for self-contained render features
#include "shading_rate.h"
#include "gpu_util.h"
#include "post.h"
#include "vulkan_setup.h"
#include <stdlib.h>
#include <string.h>

/// Memory

static bool allocate(VulkanContext *ctx, VkMemoryRequirements req,
                     VkMemoryPropertyFlags wanted, bool address,
                     VkDeviceMemory *out) {
  VkPhysicalDeviceMemoryProperties props;
  vkGetPhysicalDeviceMemoryProperties(ctx->physicalDevice, &props);
  for (uint32_t i = 0; i < props.memoryTypeCount; ++i) {
    if (!(req.memoryTypeBits & (1u << i)) ||
        (props.memoryTypes[i].propertyFlags & wanted) != wanted)
      continue;
    const VkMemoryAllocateFlagsInfo flags = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
        .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    const VkMemoryAllocateInfo info = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = address ? &flags : NULL,
        .allocationSize = req.size,
        .memoryTypeIndex = i};
    if (vkAllocateMemory(ctx->device, &info, NULL, out) == VK_SUCCESS)
      return true;
  }
  return false;
}

static bool create_buffer(VulkanContext *ctx, VkDeviceSize size, bool host,
                          ObsGpuBuffer *out) {
  *out = (ObsGpuBuffer){0};
  const VkBufferCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = size,
      .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
               VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
               VK_BUFFER_USAGE_TRANSFER_DST_BIT |
               VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
               VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
  if (vkCreateBuffer(ctx->device, &info, NULL, &out->buffer) != VK_SUCCESS)
    return false;
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(ctx->device, out->buffer, &req);
  if (!allocate(ctx, req,
                host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                           VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                     : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                true, &out->memory) ||
      vkBindBufferMemory(ctx->device, out->buffer, out->memory, 0) !=
          VK_SUCCESS ||
      (host && vkMapMemory(ctx->device, out->memory, 0, size, 0,
                           &out->mapped) != VK_SUCCESS)) {
    obs_gpu_buffer_destroy(ctx, out);
    return false;
  }
  const VkBufferDeviceAddressInfo address = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
      .buffer = out->buffer};
  out->address = vkGetBufferDeviceAddress(ctx->device, &address);
  return true;
}

bool obs_gpu_buffer_create(VulkanContext *ctx, VkDeviceSize size,
                           ObsGpuBuffer *out) {
  return create_buffer(ctx, size, true, out);
}
bool obs_gpu_buffer_create_local(VulkanContext *ctx, VkDeviceSize size,
                                 ObsGpuBuffer *out) {
  return create_buffer(ctx, size, false, out);
}

void obs_gpu_buffer_destroy(VulkanContext *ctx, ObsGpuBuffer *buffer) {
  if (buffer->buffer)
    vkDestroyBuffer(ctx->device, buffer->buffer, NULL);
  if (buffer->memory)
    vkFreeMemory(ctx->device, buffer->memory, NULL);
  *buffer = (ObsGpuBuffer){0};
}

/// Volumes

static bool upload_volume(VulkanContext *ctx, VkBuffer source, VkImage image,
                          const uint32_t size[3]) {
  VkCommandBuffer cmd;
  const VkCommandBufferAllocateInfo alloc = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = ctx->commandPool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1};
  if (vkAllocateCommandBuffers(ctx->device, &alloc, &cmd) != VK_SUCCESS)
    return false;
  const VkCommandBufferBeginInfo begin = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
  vkBeginCommandBuffer(cmd, &begin);
  VkImageMemoryBarrier barrier = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = image,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                       &barrier);
  const VkBufferImageCopy copy = {
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .imageExtent = {size[0], size[1], size[2]}};
  vkCmdCopyBufferToImage(cmd, source, image,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
  barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0,
                       NULL, 1, &barrier);
  bool ok = vkEndCommandBuffer(cmd) == VK_SUCCESS;
  const VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                               .commandBufferCount = 1,
                               .pCommandBuffers = &cmd};
  ok = ok &&
       vkQueueSubmit(ctx->graphicsQueue, 1, &submit, VK_NULL_HANDLE) ==
           VK_SUCCESS &&
       vkQueueWaitIdle(ctx->graphicsQueue) == VK_SUCCESS;
  vkFreeCommandBuffers(ctx->device, ctx->commandPool, 1, &cmd);
  return ok;
}

bool obs_gpu_volume_target_create(VulkanContext *ctx, const uint32_t size[3],
                                  VkFormat format, VkImageUsageFlags usage,
                                  ObsGpuImage *out) {
  *out = (ObsGpuImage){0};
  const VkImageCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = VK_IMAGE_TYPE_3D,
      .format = format,
      .extent = {size[0], size[1], size[2]},
      .mipLevels = 1,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = usage};
  bool ok = vkCreateImage(ctx->device, &info, NULL, &out->image) == VK_SUCCESS;
  if (ok) {
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(ctx->device, out->image, &req);
    ok = allocate(ctx, req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, false,
                  &out->memory) &&
         vkBindImageMemory(ctx->device, out->image, out->memory, 0) ==
             VK_SUCCESS;
  }
  const VkImageViewCreateInfo view = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = out->image,
      .viewType = VK_IMAGE_VIEW_TYPE_3D,
      .format = format,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  ok = ok &&
       vkCreateImageView(ctx->device, &view, NULL, &out->view) == VK_SUCCESS;
  if (!ok)
    obs_gpu_image_destroy(ctx, out);
  return ok;
}

bool obs_gpu_volume_create(VulkanContext *ctx, const uint32_t size[3],
                           const float *rgba, ObsGpuImage *out) {
  *out = (ObsGpuImage){0};
  const size_t values = (size_t)size[0] * size[1] * size[2] * 4;
  ObsGpuBuffer staging;
  if (!values ||
      !obs_gpu_buffer_create(ctx, values * sizeof(_Float16), &staging))
    return false;
  _Float16 *texels = staging.mapped;
  for (size_t i = 0; i < values; ++i)
    texels[i] = (_Float16)rgba[i];
  const bool ok =
      obs_gpu_volume_target_create(
          ctx, size, VK_FORMAT_R16G16B16A16_SFLOAT,
          VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, out) &&
      upload_volume(ctx, staging.buffer, out->image, size);
  obs_gpu_buffer_destroy(ctx, &staging);
  if (!ok)
    obs_gpu_image_destroy(ctx, out);
  return ok;
}

bool obs_gpu_view_create(VulkanContext *ctx, VkImage image, VkFormat format,
                         uint32_t mip, VkImageView *out) {
  const VkImageViewCreateInfo view = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = image,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = format,
      .subresourceRange = {format == VK_FORMAT_D32_SFLOAT ? VK_IMAGE_ASPECT_DEPTH_BIT
                                                                 : VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0, 1}};
  return vkCreateImageView(ctx->device, &view, NULL, out) == VK_SUCCESS;
}

bool obs_gpu_layer_view_create(VulkanContext *ctx, VkImage image,
                               VkFormat format, uint32_t mip, uint32_t first,
                               uint32_t layers, VkImageView *out) {
  const VkImageViewCreateInfo view = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = image,
      .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY,
      .format = format,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip,
                           mip ? 1 : VK_REMAINING_MIP_LEVELS, first, layers}};
  return vkCreateImageView(ctx->device, &view, NULL, out) == VK_SUCCESS;
}

static bool create_image(VulkanContext *ctx, VkExtent2D size, uint32_t mips,
                         uint32_t layers, VkFormat format,
                         VkImageUsageFlags usage, ObsGpuImage *out) {
  *out = (ObsGpuImage){0};
  const VkImageCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = format,
      .extent = {size.width, size.height, 1},
      .mipLevels = mips,
      .arrayLayers = layers ? layers : 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = usage};
  bool ok = vkCreateImage(ctx->device, &info, NULL, &out->image) == VK_SUCCESS;
  if (ok) {
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(ctx->device, out->image, &req);
    ok = allocate(ctx, req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, false,
                  &out->memory) &&
         vkBindImageMemory(ctx->device, out->image, out->memory, 0) ==
             VK_SUCCESS &&
         (layers ? obs_gpu_layer_view_create(ctx, out->image, format, 0, 0,
                                             layers, &out->view)
                 : obs_gpu_view_create(ctx, out->image, format, 0, &out->view));
  }
  if (!ok)
    obs_gpu_image_destroy(ctx, out);
  return ok;
}

bool obs_gpu_target_create(VulkanContext *ctx, VkExtent2D size, uint32_t mips,
                           VkFormat format, VkImageUsageFlags usage,
                           ObsGpuImage *out) {
  return create_image(ctx, size, mips, 0, format, usage, out);
}
bool obs_gpu_array_create(VulkanContext *ctx, VkExtent2D size, uint32_t mips,
                          uint32_t layers, VkFormat format,
                          VkImageUsageFlags usage, ObsGpuImage *out) {
  return create_image(ctx, size, mips, layers, format, usage, out);
}

void obs_gpu_image_destroy(VulkanContext *ctx, ObsGpuImage *image) {
  if (image->view)
    vkDestroyImageView(ctx->device, image->view, NULL);
  if (image->image)
    vkDestroyImage(ctx->device, image->image, NULL);
  if (image->memory)
    vkFreeMemory(ctx->device, image->memory, NULL);
  *image = (ObsGpuImage){0};
}

/// Pipelines

VkShaderModule obs_gpu_shader(VulkanContext *ctx, const unsigned char *code,
                              size_t size) {
  /* xxd arrays are only byte-aligned; SPIR-V words need four. */
  uint32_t *words = malloc(size);
  VkShaderModule module = VK_NULL_HANDLE;
  if (!words)
    return module;
  memcpy(words, code, size);
  const VkShaderModuleCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = size,
      .pCode = words};
  if (vkCreateShaderModule(ctx->device, &info, NULL, &module) != VK_SUCCESS)
    module = VK_NULL_HANDLE;
  free(words);
  return module;
}

VkPipeline obs_gpu_pipeline_create(VulkanContext *ctx,
                                   const ObsGpuPipelineDesc *desc) {
  for (uint32_t i = 0; i < desc->stage_count; ++i)
    if (!desc->stages[i].module)
      return VK_NULL_HANDLE;
  const VkPipelineVertexInputStateCreateInfo vertices = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  const VkPipelineInputAssemblyStateCreateInfo assembly = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
  const VkPipelineViewportStateCreateInfo viewport = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1,
      .scissorCount = 1};
  const VkPipelineRasterizationStateCreateInfo raster = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .polygonMode =
          desc->lines ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL,
      .cullMode = VK_CULL_MODE_NONE,
      .lineWidth = 1.0f};
  const VkPipelineMultisampleStateCreateInfo multisample = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples =
          desc->samples ? desc->samples : ctx->rasterizationSamples};
  const VkPipelineColorBlendAttachmentState target = {
      .blendEnable = desc->blend || desc->add,
      .srcColorBlendFactor =
          desc->add ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA,
      .dstColorBlendFactor = desc->add ? VK_BLEND_FACTOR_ONE
                                       : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
      .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
      .colorWriteMask = desc->mute ? 0 : 0xF};
  const VkPipelineColorBlendStateCreateInfo blend = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &target};
  const VkPipelineDepthStencilStateCreateInfo depth = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
      .depthTestEnable = desc->depth,
      .depthWriteEnable = desc->depth && !desc->behind,
      .depthCompareOp = desc->again ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS};
  const VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT,
                                   VK_DYNAMIC_STATE_SCISSOR};
  const VkPipelineDynamicStateCreateInfo dynamic = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
      .dynamicStateCount = 2,
      .pDynamicStates = states};
  const VkFormat color = desc->color ? desc->color : OBS_SCENE_COLOR_FORMAT;
  const VkPipelineRenderingCreateInfo rendering = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
      .colorAttachmentCount = 1,
      .pColorAttachmentFormats = &color,
      .depthAttachmentFormat =
          desc->depth ? ctx->primary->depthFormat : VK_FORMAT_UNDEFINED};
  const VkGraphicsPipelineCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .pNext = desc->coarse ? obs_shading_rate_state(ctx, &rendering) : &rendering,
      .flags = desc->depth ? obs_shading_rate_flags(ctx) : 0,
      .stageCount = desc->stage_count,
      .pStages = desc->stages,
      .pVertexInputState = &vertices,
      .pInputAssemblyState = &assembly,
      .pViewportState = &viewport,
      .pRasterizationState = &raster,
      .pMultisampleState = &multisample,
      .pDepthStencilState = &depth,
      .pColorBlendState = &blend,
      .pDynamicState = &dynamic,
      .layout = desc->layout};
  VkPipeline pipeline = VK_NULL_HANDLE;
  if (vkCreateGraphicsPipelines(ctx->device, VK_NULL_HANDLE, 1, &info, NULL,
                                &pipeline) != VK_SUCCESS)
    return VK_NULL_HANDLE;
  obs_vk_name_object(ctx, VK_OBJECT_TYPE_PIPELINE,
                     (uint64_t)(uintptr_t)pipeline, desc->name);
  return pipeline;
}

VkPipeline obs_gpu_compute_create(VulkanContext *ctx, VkPipelineLayout layout,
                                  const unsigned char *code, size_t size,
                                  const char *name) {
  const VkShaderModule module = obs_gpu_shader(ctx, code, size);
  VkPipeline pipeline = VK_NULL_HANDLE;
  if (!module)
    return pipeline;
  const VkComputePipelineCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .module = module,
                .pName = "main"},
      .layout = layout};
  if (vkCreateComputePipelines(ctx->device, VK_NULL_HANDLE, 1, &info, NULL,
                               &pipeline) != VK_SUCCESS)
    pipeline = VK_NULL_HANDLE;
  vkDestroyShaderModule(ctx->device, module, NULL);
  if (pipeline)
    obs_vk_name_object(ctx, VK_OBJECT_TYPE_PIPELINE,
                       (uint64_t)(uintptr_t)pipeline, name);
  return pipeline;
}
