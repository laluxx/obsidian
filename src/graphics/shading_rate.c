/// shading_rate — light worked out finely only where the eye would notice
#include "shading_rate.h"
#include "gpu_util.h"
#include "rate.comp.spv.h"
#include "renderer.h"
#include "vulkan_setup.h"
#include <math.h>
#include <string.h>

/// State

ObsShadingRateSettings obsShadingRate = {.on = false, .milliseconds = 7.9f, .least = 0.010f, .most = 0.030f};

typedef struct { mat4 before; float size[2]; int32_t tile; float bear; } RatePush;

static struct {
  ObsGpuImage image;
  VkExtent2D size; /* of the picture it is for */
  VkDescriptorSetLayout set_layout;
  VkDescriptorPool pool;
  VkDescriptorSet sets[MAX_FRAMES_IN_FLIGHT];
  VkPipelineLayout layout;
  VkPipeline pipeline;
  VkSampler sampler;
  VkQueryPool clock;
  bool clocked[MAX_FRAMES_IN_FLIGHT], fresh;
  int tile;
  float bear, ms;
  VkRenderingFragmentShadingRateAttachmentInfoKHR attachment;
  bool attached;
} s;

ObsShadingRateNow obs_shading_rate_now(void) { return (ObsShadingRateNow){s.ms, s.attached ? s.bear : 0.0f}; }
const void *obs_shading_rate_attachment(void) { return s.attached ? &s.attachment : NULL; }

/// Device

void *obs_shading_rate_features(VulkanContext *ctx, void *next) {
  static VkPhysicalDeviceFragmentShadingRateFeaturesKHR wanted;
  VkPhysicalDeviceFragmentShadingRateFeaturesKHR can = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR};
  VkPhysicalDeviceFeatures2 features = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &can};
  vkGetPhysicalDeviceFeatures2(ctx->physicalDevice, &features);
  VkPhysicalDeviceFragmentShadingRatePropertiesKHR limits = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_PROPERTIES_KHR};
  VkPhysicalDeviceProperties2 properties = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &limits};
  vkGetPhysicalDeviceProperties2(ctx->physicalDevice, &properties);
  VkFormatProperties format;
  vkGetPhysicalDeviceFormatProperties(ctx->physicalDevice, VK_FORMAT_R8_UINT, &format);
  s.tile = (int)limits.minFragmentShadingRateAttachmentTexelSize.width;
  if (s.tile < 16)
    s.tile = 16 <= (int)limits.maxFragmentShadingRateAttachmentTexelSize.width ? 16 : 0;
  ctx->shadingRateEnabled = can.pipelineFragmentShadingRate && can.attachmentFragmentShadingRate && s.tile &&
                            ctx->shaderStorageImageExtendedFormatsEnabled &&
                            (format.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT);
  if (!ctx->shadingRateEnabled)
    return next;
  wanted = (VkPhysicalDeviceFragmentShadingRateFeaturesKHR){
      .sType = can.sType, .pNext = next, .pipelineFragmentShadingRate = VK_TRUE, .attachmentFragmentShadingRate = VK_TRUE};
  return &wanted;
}

VkPipelineCreateFlags obs_shading_rate_flags(const VulkanContext *ctx) {
  return ctx->shadingRateEnabled ? VK_PIPELINE_CREATE_RENDERING_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR : 0;
}
const void *obs_shading_rate_state(const VulkanContext *ctx, const void *next) {
  static VkPipelineFragmentShadingRateStateCreateInfoKHR state;
  if (!ctx->shadingRateEnabled)
    return next;
  state = (VkPipelineFragmentShadingRateStateCreateInfoKHR){
      .sType = VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR,
      .pNext = next, .fragmentSize = {1, 1},
      .combinerOps = {VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR, VK_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_KHR}};
  return &state;
}

void obs_shading_rate_create(VulkanContext *ctx) {
  if (!ctx->shadingRateEnabled || s.pipeline)
    return;
  const VkDescriptorSetLayoutBinding bindings[2] = {
      {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
      {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL}};
  const VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, MAX_FRAMES_IN_FLIGHT}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, MAX_FRAMES_IN_FLIGHT}};
  VkDescriptorSetLayout layouts[MAX_FRAMES_IN_FLIGHT];
  bool ok = vkCreateDescriptorSetLayout(ctx->device, &(VkDescriptorSetLayoutCreateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = bindings}, NULL, &s.set_layout) == VK_SUCCESS;
  for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i)
    layouts[i] = s.set_layout;
  ok = ok && vkCreateDescriptorPool(ctx->device, &(VkDescriptorPoolCreateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = MAX_FRAMES_IN_FLIGHT, .poolSizeCount = 2, .pPoolSizes = sizes}, NULL, &s.pool) == VK_SUCCESS &&
       vkAllocateDescriptorSets(ctx->device, &(VkDescriptorSetAllocateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = s.pool, .descriptorSetCount = MAX_FRAMES_IN_FLIGHT, .pSetLayouts = layouts}, s.sets) == VK_SUCCESS &&
       vkCreatePipelineLayout(ctx->device, &(VkPipelineLayoutCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &s.set_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &(VkPushConstantRange){VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RatePush)}}, NULL, &s.layout) == VK_SUCCESS &&
       vkCreateSampler(ctx->device, &(VkSamplerCreateInfo){.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE}, NULL, &s.sampler) == VK_SUCCESS &&
       vkCreateQueryPool(ctx->device, &(VkQueryPoolCreateInfo){.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 2 * MAX_FRAMES_IN_FLIGHT}, NULL, &s.clock) == VK_SUCCESS;
  if (ok)
    s.pipeline = obs_gpu_compute_create(ctx, s.layout, rate_comp_spv, sizeof(rate_comp_spv), "ShadingRate");
  s.bear = obsShadingRate.least;
}

void obs_shading_rate_destroy(VulkanContext *ctx) {
  const int tile = s.tile;
  obs_gpu_image_destroy(ctx, &s.image);
  if (s.pipeline)
    vkDestroyPipeline(ctx->device, s.pipeline, NULL);
  if (s.layout)
    vkDestroyPipelineLayout(ctx->device, s.layout, NULL);
  if (s.pool)
    vkDestroyDescriptorPool(ctx->device, s.pool, NULL);
  if (s.set_layout)
    vkDestroyDescriptorSetLayout(ctx->device, s.set_layout, NULL);
  if (s.sampler)
    vkDestroySampler(ctx->device, s.sampler, NULL);
  if (s.clock)
    vkDestroyQueryPool(ctx->device, s.clock, NULL);
  memset(&s, 0, sizeof(s));
  s.tile = tile;
}

/// Every frame

/* Quick to give way, slow to ask for more, or it would swing. */
static void govern(void) {
  const ObsShadingRateSettings *set = &obsShadingRate;
  if (set->milliseconds > 0.0f && s.ms > 0.0f) {
    const float over = s.ms / set->milliseconds - 1.0f;
    if (over > 0.0f || over < -0.12f)
      s.bear *= expf(fminf(fmaxf(over, -0.5f), 0.5f) * (over > 0.0f ? 0.10f : 0.03f));
  }
  s.bear = fminf(fmaxf(s.bear, set->least), set->most);
}

void obs_shading_rate_clock(VulkanContext *ctx, VkCommandBuffer cmd, bool end) {
  if (!s.clock)
    return;
  const uint32_t f = ctx->currentFrame, first = 2 * f;
  if (end) {
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.clock, first + 1);
    s.clocked[f] = true;
    return;
  }
  uint64_t at[2];
  if (s.clocked[f] && vkGetQueryPoolResults(ctx->device, s.clock, first, 2, sizeof(at), at, sizeof(at[0]), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && at[1] > at[0]) {
    static float period;
    if (period == 0.0f) {
      VkPhysicalDeviceProperties p;
      vkGetPhysicalDeviceProperties(ctx->physicalDevice, &p);
      period = p.limits.timestampPeriod;
    }
    const float ms = (float)((double)(at[1] - at[0]) * (double)period * 1e-6);
    s.ms = s.ms > 0.0f ? s.ms + 0.12f * (ms - s.ms) : ms;
    govern();
  }
  vkCmdResetQueryPool(cmd, s.clock, first, 2);
  vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, s.clock, first);
}

const void *obs_shading_rate_prepare(VulkanContext *ctx, ObsWindow *w, VkCommandBuffer cmd, VkImageView last) {
  s.attached = false;
  if (!s.pipeline || !obsShadingRate.on || !last)
    return NULL;
  const VkExtent2D size = w->swapChainExtent, tiles = {(size.width + (uint32_t)s.tile - 1) / (uint32_t)s.tile, (size.height + (uint32_t)s.tile - 1) / (uint32_t)s.tile};
  if (!s.image.image || s.size.width != size.width || s.size.height != size.height) {
    if (s.image.image)
      vkDeviceWaitIdle(ctx->device);
    obs_gpu_image_destroy(ctx, &s.image);
    if (!obs_gpu_target_create(ctx, tiles, 1, VK_FORMAT_R8_UINT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR, &s.image))
      return NULL;
    s.size = size;
    s.fresh = true;
  }
  const uint32_t f = ctx->currentFrame;
  const VkDescriptorImageInfo from = {s.sampler, last, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, to = {VK_NULL_HANDLE, s.image.view, VK_IMAGE_LAYOUT_GENERAL};
  const VkWriteDescriptorSet writes[2] = {
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = s.sets[f], .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &from},
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = s.sets[f], .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &to}};
  vkUpdateDescriptorSets(ctx->device, 2, writes, 0, NULL);
  const VkImageSubresourceRange whole = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  VkImageMemoryBarrier turn = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = s.image.image, .subresourceRange = whole,
                               .srcAccessMask = 0, .dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL};
  const VkMemoryBarrier read = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &read, 0, NULL, 1, &turn);
  RatePush push = {.size = {(float)size.width, (float)size.height}, .tile = s.tile, .bear = s.bear};
  mat4 back;
  const UniformBufferObject *now = ctx->uboMapped[f][0];
  glm_mat4_inv((vec4 *)now->vp, back);
  glm_mat4_mul(CTX_LIGHTING(ctx)->prev_vp, back, push.before);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.pipeline);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.layout, 0, 1, &s.sets[f], 0, NULL);
  vkCmdPushConstants(cmd, s.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
  vkCmdDispatch(cmd, (tiles.width + 7) / 8, (tiles.height + 7) / 8, 1);
  turn.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  turn.dstAccessMask = VK_ACCESS_FRAGMENT_SHADING_RATE_ATTACHMENT_READ_BIT_KHR;
  turn.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
  turn.newLayout = VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR;
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR, 0, 0, NULL, 0, NULL, 1, &turn);
  s.attachment = (VkRenderingFragmentShadingRateAttachmentInfoKHR){
      .sType = VK_STRUCTURE_TYPE_RENDERING_FRAGMENT_SHADING_RATE_ATTACHMENT_INFO_KHR, .imageView = s.image.view,
      .imageLayout = VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR,
      .shadingRateAttachmentTexelSize = {(uint32_t)s.tile, (uint32_t)s.tile}};
  s.attached = true;
  return &s.attachment;
}
