/// post — lens, atmosphere and tone mapping between the scene and the screen
#include "exposure.h"
#include "post.h"
#include "camera.h"
#include "gpu_util.h"
#include "post_air.frag.spv.h"
#include "post_bloom.frag.spv.h"
#include "post_composite.frag.spv.h"
#include "post_dof.frag.spv.h"
#include "post_tonemap.frag.spv.h"
#include "post.vert.spv.h"
#include "renderer.h"
#include "vulkan_setup.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/// State

#define BLOOM_LEVELS 7u
#define METER_TEXELS 4096u
#define BINDINGS 5u

ObsDofSettings dofSettings = OBS_DOF_SETTINGS_DEFAULT;
ObsPostSettings postSettings = OBS_POST_SETTINGS_DEFAULT;

typedef struct { float right[4], up[4], forward[4], eye[4], depth[2], radius, density; } AirPush;
typedef struct { float sun[4], haze[4], depth[2]; } CompositePush;
typedef struct { float depth_a, depth_b, focus, coc_scale, max_radius; } DofPush;
typedef struct { int32_t up, first; float spread; } BloomPush;
typedef struct { float exposure, bloom, vignette, grain; int32_t curve; float seed, saturation, outline, dark[4], bright[4]; } TonemapPush;
_Static_assert(sizeof(TonemapPush) == 64, "agrees with post_tonemap.frag");
#define PUSH_BYTES 80u
_Static_assert(sizeof(AirPush) == PUSH_BYTES, "the push range fits every pass");

/* Which image a set reads as its source; the rest never changes. */
enum { SET_SCENE, SET_COMPOSED, SET_BLOOM, SET_COUNT = SET_BLOOM + BLOOM_LEVELS };

struct ObsPost {
  VkDescriptorPool pool;
  uint32_t bloom_levels;
  ObsGpuImage scene[MAX_FRAMES_IN_FLIGHT];
  ObsGpuImage air[MAX_FRAMES_IN_FLIGHT];
  ObsGpuImage selection[MAX_FRAMES_IN_FLIGHT];
  bool selected; /* this frame drew into it */
  ObsGpuImage bloom[MAX_FRAMES_IN_FLIGHT];
  VkImageView blurred[MAX_FRAMES_IN_FLIGHT]; /* every level of it */
  bool blurs[MAX_FRAMES_IN_FLIGHT];
  VkImageView bloom_level[MAX_FRAMES_IN_FLIGHT][BLOOM_LEVELS];
  VkDescriptorSet sets[MAX_FRAMES_IN_FLIGHT][SET_COUNT];
  ObsGpuBuffer meter[MAX_FRAMES_IN_FLIGHT];
  uint32_t metered[MAX_FRAMES_IN_FLIGHT]; /* texels written, or 0 */
  ObsGpuBuffer focus[MAX_FRAMES_IN_FLIGHT];
  float focus_depth[MAX_FRAMES_IN_FLIGHT][2]; /* projection it was taken with */
};

enum { PASS_AIR, PASS_COMPOSITE, PASS_DOF, PASS_DOWN, PASS_UP, PASS_TONEMAP, PASS_COUNT };
static VkPipeline s_pipelines[PASS_COUNT];
static VkDescriptorSetLayout s_set_layout;
static VkPipelineLayout s_layout;
static VkSampler s_sampler;
static ObsExposure s_eye;
static float s_elapsed;
static uint32_t s_frame;
static float s_distances[OBS_FOCUS_POINTS];
static bool s_measured;

/// Resources

static bool ensure_layouts(VulkanContext *ctx) {
  if (s_layout)
    return true;
  const VkSamplerCreateInfo sampler = {
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .magFilter = VK_FILTER_LINEAR,
      .minFilter = VK_FILTER_LINEAR,
      .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
      .maxLod = VK_LOD_CLAMP_NONE,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
  VkDescriptorSetLayoutBinding bindings[BINDINGS];
  for (uint32_t i = 0; i < BINDINGS; ++i)
    bindings[i] = (VkDescriptorSetLayoutBinding){
        .binding = i,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount = 1,
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
  const VkDescriptorSetLayoutCreateInfo set = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = BINDINGS,
      .pBindings = bindings};
  if ((!s_sampler &&
       vkCreateSampler(ctx->device, &sampler, NULL, &s_sampler) != VK_SUCCESS) ||
      (!s_set_layout &&
       vkCreateDescriptorSetLayout(ctx->device, &set, NULL, &s_set_layout) !=
           VK_SUCCESS))
    return false;
  if (!ctx->lightingSetLayout)
    return true; /* sets can exist before the pipelines need this layout */
  const VkDescriptorSetLayout sets[2] = {s_set_layout, ctx->lightingSetLayout};
  const VkPushConstantRange range = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, PUSH_BYTES};
  const VkPipelineLayoutCreateInfo layout = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 2,
      .pSetLayouts = sets,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &range};
  return vkCreatePipelineLayout(ctx->device, &layout, NULL, &s_layout) ==
         VK_SUCCESS;
}

static void write_set(VulkanContext *ctx, VkDescriptorSet set,
                      const VkImageView views[BINDINGS]) {
  VkDescriptorImageInfo images[BINDINGS];
  VkWriteDescriptorSet writes[BINDINGS];
  for (uint32_t i = 0; i < BINDINGS; ++i) {
    images[i] = (VkDescriptorImageInfo){
        s_sampler, views[i],
        i == 1 || i == 4 ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
               : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    writes[i] = (VkWriteDescriptorSet){
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set,
        .dstBinding = i,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &images[i]};
  }
  vkUpdateDescriptorSets(ctx->device, BINDINGS, writes, 0, NULL);
}

static VkExtent2D level_extent(const ObsWindow *w, uint32_t level) {
  const uint32_t x = w->swapChainExtent.width >> (level + 1);
  const uint32_t y = w->swapChainExtent.height >> (level + 1);
  return (VkExtent2D){x ? x : 1, y ? y : 1};
}

bool obs_post_window_create(VulkanContext *ctx, ObsWindow *w) {
  if (w->post)
    return true;
  if (!ensure_layouts(ctx))
    return false;
  struct ObsPost *post = w->post = calloc(1, sizeof(*post));
  if (!post)
    return false;
  const VkExtent2D full = w->swapChainExtent, half = level_extent(w, 0);
  while (post->bloom_levels < BLOOM_LEVELS &&
         (half.width >> post->bloom_levels) > 1 &&
         (half.height >> post->bloom_levels) > 1)
    ++post->bloom_levels;
  if (!post->bloom_levels)
    post->bloom_levels = 1;
  const uint32_t sets = MAX_FRAMES_IN_FLIGHT * SET_COUNT;
  const VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                     sets * BINDINGS};
  const VkDescriptorPoolCreateInfo pool = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = sets,
      .poolSizeCount = 1,
      .pPoolSizes = &size};
  bool ok = vkCreateDescriptorPool(ctx->device, &pool, NULL, &post->pool) ==
            VK_SUCCESS;
  const VkImageUsageFlags target =
      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  for (uint32_t f = 0; ok && f < MAX_FRAMES_IN_FLIGHT; ++f) {
    ok = obs_gpu_target_create(ctx, full, 1, OBS_SCENE_COLOR_FORMAT,
                               target | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                               &post->scene[f]) &&
         obs_gpu_target_create(ctx, half, 1, OBS_SCENE_COLOR_FORMAT, target,
                               &post->air[f]) &&
         obs_gpu_target_create(ctx, full, 1, VK_FORMAT_D32_SFLOAT,
                               VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                   VK_IMAGE_USAGE_SAMPLED_BIT,
                               &post->selection[f]) &&
         obs_gpu_target_create(ctx, half, post->bloom_levels,
                               OBS_SCENE_COLOR_FORMAT,
                               target | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                               &post->bloom[f]) &&
         obs_gpu_buffer_create(ctx, METER_TEXELS * 4 * sizeof(_Float16),
                               &post->meter[f]) &&
         obs_gpu_buffer_create(ctx, OBS_FOCUS_POINTS * sizeof(float),
                               &post->focus[f]);
    for (uint32_t l = 0; ok && l < post->bloom_levels; ++l)
      ok = obs_gpu_view_create(ctx, post->bloom[f].image,
                               OBS_SCENE_COLOR_FORMAT, l,
                               &post->bloom_level[f][l]);
    const VkImageViewCreateInfo every = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = post->bloom[f].image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = OBS_SCENE_COLOR_FORMAT,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, post->bloom_levels, 0, 1}};
    ok = ok && vkCreateImageView(ctx->device, &every, NULL, &post->blurred[f]) == VK_SUCCESS;
    VkDescriptorSetLayout layouts[SET_COUNT];
    for (uint32_t i = 0; i < SET_COUNT; ++i)
      layouts[i] = s_set_layout;
    const VkDescriptorSetAllocateInfo alloc = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = post->pool,
        .descriptorSetCount = SET_COUNT,
        .pSetLayouts = layouts};
    ok = ok && vkAllocateDescriptorSets(ctx->device, &alloc, post->sets[f]) ==
                   VK_SUCCESS;
    for (uint32_t i = 0; ok && i < SET_BLOOM + post->bloom_levels; ++i) {
      const VkImageView source =
          i == SET_SCENE      ? post->scene[f].view
          : i == SET_COMPOSED ? w->transmissionView[f]
                              : post->bloom_level[f][i - SET_BLOOM];
      write_set(ctx, post->sets[f][i],
                (VkImageView[]){source, w->depthImageView[f], post->air[f].view,
                                post->bloom_level[f][0],
                                post->selection[f].view});
    }
  }
  if (!ok)
    obs_post_window_destroy(ctx, w);
  return ok;
}

void obs_post_window_destroy(VulkanContext *ctx, ObsWindow *w) {
  struct ObsPost *post = w->post;
  if (!post)
    return;
  for (uint32_t f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
    for (uint32_t l = 0; l < BLOOM_LEVELS; ++l)
      if (post->bloom_level[f][l])
        vkDestroyImageView(ctx->device, post->bloom_level[f][l], NULL);
    if (post->blurred[f])
      vkDestroyImageView(ctx->device, post->blurred[f], NULL);
    obs_gpu_image_destroy(ctx, &post->scene[f]);
    obs_gpu_image_destroy(ctx, &post->air[f]);
    obs_gpu_image_destroy(ctx, &post->selection[f]);
    obs_gpu_image_destroy(ctx, &post->bloom[f]);
    obs_gpu_buffer_destroy(ctx, &post->meter[f]);
    obs_gpu_buffer_destroy(ctx, &post->focus[f]);
  }
  if (post->pool)
    vkDestroyDescriptorPool(ctx->device, post->pool, NULL);
  free(post);
  w->post = NULL;
}

VkImage obs_post_scene_image(const ObsWindow *w, uint32_t frame) {
  return w->post ? w->post->scene[frame].image : VK_NULL_HANDLE;
}

uint32_t obs_post_blurred(const ObsWindow *w, uint32_t frame, VkImageView *view) {
  *view = w->post ? w->post->blurred[frame] : VK_NULL_HANDLE;
  return w->post && w->post->blurs[frame] ? w->post->bloom_levels : 0;
}

VkSampler obs_post_sampler(void) { return s_sampler; }

VkImageView obs_post_scene_view(const ObsWindow *w, uint32_t frame) {
  return w->post ? w->post->scene[frame].view : VK_NULL_HANDLE;
}

/// Pipelines

void obs_post_pipeline_create(VulkanContext *ctx) {
  if (!ensure_layouts(ctx) || !s_layout) {
    fprintf(stderr, "Post-processing layouts unavailable\n");
    exit(EXIT_FAILURE);
  }
  const struct { const unsigned char *code; size_t size; const char *name; } passes[PASS_COUNT] = {
      [PASS_AIR] = {post_air_frag_spv, sizeof(post_air_frag_spv), "Post air"},
      [PASS_COMPOSITE] = {post_composite_frag_spv, sizeof(post_composite_frag_spv), "Post composite"},
      [PASS_DOF] = {post_dof_frag_spv, sizeof(post_dof_frag_spv), "Depth of field"},
      [PASS_DOWN] = {post_bloom_frag_spv, sizeof(post_bloom_frag_spv), "Bloom down"},
      [PASS_UP] = {post_bloom_frag_spv, sizeof(post_bloom_frag_spv), "Bloom up"},
      [PASS_TONEMAP] = {post_tonemap_frag_spv, sizeof(post_tonemap_frag_spv), "Tone mapping"}};
  const VkShaderModule vs =
      obs_gpu_shader(ctx, post_vert_spv, sizeof(post_vert_spv));
  for (int i = 0; i < PASS_COUNT; ++i) {
    const VkShaderModule fs = obs_gpu_shader(ctx, passes[i].code, passes[i].size);
    const VkPipelineShaderStageCreateInfo stages[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_VERTEX_BIT,
         .module = vs,
         .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
         .module = fs,
         .pName = "main"}};
    /* The interface loads every sample, so the display pass writes them all. */
    s_pipelines[i] = obs_gpu_pipeline_create(
        ctx, &(ObsGpuPipelineDesc){
                 .stages = stages,
                 .stage_count = 2,
                 .layout = s_layout,
                 .color = i == PASS_TONEMAP ? ctx->primary->swapChainImageFormat
                                            : OBS_SCENE_COLOR_FORMAT,
                 .samples = i == PASS_TONEMAP ? ctx->rasterizationSamples
                                              : VK_SAMPLE_COUNT_1_BIT,
                 .blend = i == PASS_UP,
                 .name = passes[i].name});
    if (fs)
      vkDestroyShaderModule(ctx->device, fs, NULL);
  }
  if (vs)
    vkDestroyShaderModule(ctx->device, vs, NULL);
  if (!s_pipelines[PASS_TONEMAP]) {
    fprintf(stderr, "Tone mapping pipeline unavailable\n");
    exit(EXIT_FAILURE);
  }
}

void obs_post_pipeline_destroy(VulkanContext *ctx) {
  for (int i = 0; i < PASS_COUNT; ++i) {
    if (s_pipelines[i])
      vkDestroyPipeline(ctx->device, s_pipelines[i], NULL);
    s_pipelines[i] = VK_NULL_HANDLE;
  }
}

void obs_post_shutdown(VulkanContext *ctx) {
  obs_post_pipeline_destroy(ctx);
  if (s_layout)
    vkDestroyPipelineLayout(ctx->device, s_layout, NULL);
  if (s_set_layout)
    vkDestroyDescriptorSetLayout(ctx->device, s_set_layout, NULL);
  if (s_sampler)
    vkDestroySampler(ctx->device, s_sampler, NULL);
  s_layout = VK_NULL_HANDLE;
  s_set_layout = VK_NULL_HANDLE;
  s_sampler = VK_NULL_HANDLE;
  s_eye = (ObsExposure){0};
  s_measured = false;
}

/// Exposure

void obs_post_advance(float delta_time) {
  s_elapsed += fmaxf(delta_time, 0.0f);
}

/* Reads what this frame slot measured last time; its fence has passed. */
static void read_meter(struct ObsPost *post, uint32_t f) {
  const uint32_t texels = post->metered[f];
  if (!texels)
    return;
  const _Float16 *rgba = post->meter[f].mapped;
  float sum = 0.0f;
  for (uint32_t i = 0; i < texels; ++i, rgba += 4)
    sum += obs_exposure_texel((float)rgba[0], (float)rgba[1], (float)rgba[2]);
  obs_exposure_measured(&s_eye, sum / (float)texels);
}

static float exposure(void) {
  if (!postSettings.auto_exposure)
    return postSettings.exposure;
  const float settled = obs_exposure_settle(&s_eye, s_elapsed);
  s_elapsed = 0.0f;
  return postSettings.exposure * settled;
}

/// Recording

static VkImageMemoryBarrier transition(VkImage image, VkImageAspectFlags aspect,
                                       uint32_t level, uint32_t levels,
                                       VkImageLayout from, VkImageLayout to,
                                       VkAccessFlags src, VkAccessFlags dst) {
  return (VkImageMemoryBarrier){
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .oldLayout = from,
      .newLayout = to,
      .srcAccessMask = src,
      .dstAccessMask = dst,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = image,
      .subresourceRange = {aspect, level, levels, 0, 1}};
}

#define COLOR_ACCESS                                                           \
  (VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT)
#define COLOR_STAGE VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
#define READ_LAYOUT VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
#define DRAW_LAYOUT VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL

/* Before overwriting a target whose old contents do not matter. */
static void begin_target(VkCommandBuffer cmd, VkImage image, uint32_t level) {
  const VkImageMemoryBarrier b =
      transition(image, VK_IMAGE_ASPECT_COLOR_BIT, level, 1,
                 VK_IMAGE_LAYOUT_UNDEFINED, DRAW_LAYOUT, 0, COLOR_ACCESS);
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | COLOR_STAGE,
                       COLOR_STAGE, 0, 0, NULL, 0, NULL, 1, &b);
}

static void end_target(VkCommandBuffer cmd, VkImage image, uint32_t level,
                       uint32_t levels) {
  const VkImageMemoryBarrier b =
      transition(image, VK_IMAGE_ASPECT_COLOR_BIT, level, levels, DRAW_LAYOUT,
                 READ_LAYOUT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_ACCESS_SHADER_READ_BIT);
  vkCmdPipelineBarrier(cmd, COLOR_STAGE, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                       0, 0, NULL, 0, NULL, 1, &b);
}

static void draw(VulkanContext *ctx, VkCommandBuffer cmd, int pass,
                 VkDescriptorSet set, VkExtent2D extent, VkImageView view,
                 VkImageView resolve, const void *push, uint32_t push_size) {
  const VkRenderingAttachmentInfo attachment = {
      .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
      .imageView = view,
      .imageLayout = DRAW_LAYOUT,
      .resolveMode = resolve ? VK_RESOLVE_MODE_AVERAGE_BIT : VK_RESOLVE_MODE_NONE,
      .resolveImageView = resolve,
      .resolveImageLayout = DRAW_LAYOUT,
      .loadOp = pass == PASS_UP ? VK_ATTACHMENT_LOAD_OP_LOAD
                                : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
  const VkRenderingInfo rendering = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                                     .renderArea = {{0, 0}, extent},
                                     .layerCount = 1,
                                     .colorAttachmentCount = 1,
                                     .pColorAttachments = &attachment};
  const VkViewport viewport = {
      0.0f, 0.0f, (float)extent.width, (float)extent.height, 0.0f, 1.0f};
  const VkRect2D scissor = {{0, 0}, extent};
  const VkDescriptorSet sets[2] = {set, ctx->lightingSets[ctx->currentFrame]};
  vkCmdBeginRendering(cmd, &rendering);
  vkCmdSetViewport(cmd, 0, 1, &viewport);
  vkCmdSetScissor(cmd, 0, 1, &scissor);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pipelines[pass]);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s_layout, 0, 2,
                          sets, 0, NULL);
  vkCmdPushConstants(cmd, s_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, push_size,
                     push);
  vkCmdDraw(cmd, 3, 1, 0, 0);
  vkCmdEndRendering(cmd);
}

#define DEPTH_STAGES                                                           \
  (VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |                                \
   VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT)

bool obs_post_selection_begin(VulkanContext *ctx, ObsWindow *w,
                              VkCommandBuffer cmd) {
  if (!w->post)
    return false;
  const VkImageMemoryBarrier b =
      transition(w->post->selection[ctx->currentFrame].image,
                 VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, 0,
                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                     VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT);
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, DEPTH_STAGES,
                       0, 0, NULL, 0, NULL, 1, &b);
  const VkRenderingAttachmentInfo depth = {
      .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
      .imageView = w->post->selection[ctx->currentFrame].view,
      .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .clearValue.depthStencil = {1.0f, 0}};
  vkCmdBeginRendering(
      cmd, &(VkRenderingInfo){.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                              .renderArea = {{0, 0}, w->swapChainExtent},
                              .layerCount = 1,
                              .pDepthAttachment = &depth});
  return true;
}

void obs_post_selection_end(ObsWindow *w, VkCommandBuffer cmd) {
  vkCmdEndRendering(cmd);
  w->post->selected = true;
}

/// Focus points

/* One lens belongs to one camera, so split views stay sharp and clear. */
static bool single_view(const VulkanContext *ctx) {
  return ctx->renderViewCount <= 1;
}

bool obs_post_focus_distances(float distance[OBS_FOCUS_POINTS]) {
  if (s_measured)
    memcpy(distance, s_distances, sizeof(s_distances));
  return s_measured;
}

/* As read_meter(): what this frame slot copied the last time round. */
static void read_focus(struct ObsPost *post, uint32_t f) {
  const float *p = post->focus_depth[f];
  if (p[1] == 0.0f)
    return;
  const float *depth = post->focus[f].mapped;
  for (uint32_t i = 0; i < OBS_FOCUS_POINTS; ++i)
    s_distances[i] = depth[i] >= 1.0f ? INFINITY : p[1] / (depth[i] + p[0]);
  s_measured = true;
}

/* Expects the depth image as an attachment, and leaves it one. */
static void copy_focus(VulkanContext *ctx, ObsWindow *w, VkCommandBuffer cmd) {
  struct ObsPost *post = w->post;
  const uint32_t f = ctx->currentFrame;
  const VkExtent2D size = w->swapChainExtent;
  post->focus_depth[f][1] = 0.0f;
  if (!single_view(ctx) || !dofSettings.enabled) {
    s_measured = false;
    return;
  }
  const VkAccessFlags written = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  VkImageMemoryBarrier b =
      transition(w->depthImage[f], VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1,
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, written,
                 VK_ACCESS_TRANSFER_READ_BIT);
  vkCmdPipelineBarrier(cmd, DEPTH_STAGES | COLOR_STAGE,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
  VkBufferImageCopy copy[OBS_FOCUS_POINTS];
  for (uint32_t i = 0; i < OBS_FOCUS_POINTS; ++i) {
    float at[2];
    obs_focus_point(i, at);
    const int32_t x = (int32_t)((float)size.width * 0.5f + at[0] * (float)size.height);
    const int32_t y = (int32_t)((0.5f + at[1]) * (float)size.height);
    const int32_t right = (int32_t)size.width - 1, bottom = (int32_t)size.height - 1;
    copy[i] = (VkBufferImageCopy){
        .bufferOffset = i * sizeof(float),
        .imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1},
        .imageOffset = {x < 0 ? 0 : x > right ? right : x,
                        y < 0 ? 0 : y > bottom ? bottom : y, 0},
        .imageExtent = {1, 1, 1}};
  }
  vkCmdCopyImageToBuffer(cmd, w->depthImage[f],
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         post->focus[f].buffer, OBS_FOCUS_POINTS, copy);
  b = transition(w->depthImage[f], VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1,
                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, 0,
                 written | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT);
  const VkBufferMemoryBarrier host = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .buffer = post->focus[f].buffer,
      .size = VK_WHOLE_SIZE};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       DEPTH_STAGES | COLOR_STAGE | VK_PIPELINE_STAGE_HOST_BIT, 0,
                       0, NULL, 1, &host, 1, &b);
  post->focus_depth[f][0] = camera.projection_matrix[2][2];
  post->focus_depth[f][1] = camera.projection_matrix[3][2];
}

static bool air_active(const VulkanContext *ctx) {
  return single_view(ctx) && s_pipelines[PASS_AIR] &&
         s_pipelines[PASS_COMPOSITE] &&
         (postSettings.occlusion > 0.0f || postSettings.shafts > 0.0f ||
          postSettings.haze_density > 0.0f);
}

static bool dof_active(const VulkanContext *ctx) {
  return single_view(ctx) && dofSettings.enabled && s_pipelines[PASS_DOF] &&
         dofSettings.aperture > 0.0f && dofSettings.focus_distance > 0.0f;
}

static void record_air(VulkanContext *ctx, ObsWindow *w, VkCommandBuffer cmd) {
  struct ObsPost *post = w->post;
  const uint32_t f = ctx->currentFrame;
  const float a = camera.projection_matrix[2][2];
  const float b = camera.projection_matrix[3][2];
  AirPush air = {.depth = {a, b},
                 .radius = postSettings.occlusion > 0.0f ? 0.55f : 0.0f,
                 .density = postSettings.air_density};
  for (int i = 0; i < 3; ++i) { /* rows of the view rotation are the camera axes */
    air.right[i] = camera.view_matrix[i][0] / camera.projection_matrix[0][0];
    air.up[i] = camera.view_matrix[i][1] / camera.projection_matrix[1][1];
    air.forward[i] = -camera.view_matrix[i][2];
    air.eye[i] = camera.position[i];
  }
  air.eye[3] = postSettings.shafts;
  begin_target(cmd, post->air[f].image, 0);
  draw(ctx, cmd, PASS_AIR, post->sets[f][SET_SCENE], level_extent(w, 0),
       post->air[f].view, VK_NULL_HANDLE, &air, sizeof(air));
  end_target(cmd, post->air[f].image, 0, 1);

  const DirectionalLight *sun = &CTX_LIGHTING(ctx)->sun;
  CompositePush push = {.depth = {a, b}};
  for (int i = 0; i < 3; ++i) {
    push.sun[i] = sun->color[i] * sun->color[3];
    push.haze[i] = postSettings.haze[i];
  }
  push.sun[3] = postSettings.occlusion;
  push.haze[3] = postSettings.haze_density;
  begin_target(cmd, w->transmissionImage[f], 0);
  draw(ctx, cmd, PASS_COMPOSITE, post->sets[f][SET_SCENE], w->swapChainExtent,
       w->transmissionView[f], VK_NULL_HANDLE, &push, sizeof(push));
  end_target(cmd, w->transmissionImage[f], 0, 1);
}

static void copy_scene(ObsWindow *w, VkCommandBuffer cmd, uint32_t f) {
  const VkImageAspectFlags color = VK_IMAGE_ASPECT_COLOR_BIT;
  VkImageMemoryBarrier b[2] = {
      transition(w->post->scene[f].image, color, 0, 1, READ_LAYOUT,
                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0,
                 VK_ACCESS_TRANSFER_READ_BIT),
      transition(w->transmissionImage[f], color, 0, 1, VK_IMAGE_LAYOUT_UNDEFINED,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
                 VK_ACCESS_TRANSFER_WRITE_BIT)};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 2, b);
  const VkImageCopy copy = {
      .srcSubresource = {color, 0, 0, 1},
      .dstSubresource = {color, 0, 0, 1},
      .extent = {w->swapChainExtent.width, w->swapChainExtent.height, 1}};
  vkCmdCopyImage(cmd, w->post->scene[f].image,
                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, w->transmissionImage[f],
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
  b[0] = transition(w->post->scene[f].image, color, 0, 1,
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, READ_LAYOUT, 0,
                    VK_ACCESS_SHADER_READ_BIT);
  b[1] = transition(w->transmissionImage[f], color, 0, 1,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, READ_LAYOUT,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0,
                       NULL, 2, b);
}

static void record_dof(VulkanContext *ctx, ObsWindow *w, VkCommandBuffer cmd) {
  const uint32_t f = ctx->currentFrame;
  const float height = (float)w->swapChainExtent.height;
  /* Thin lens: the disc of a point at z is aperture * |z - zf| / (z * zf)
   * image heights wide, scaled by the lens' focal length over its sensor. */
  const DofPush push = {
      .depth_a = camera.projection_matrix[2][2],
      .depth_b = camera.projection_matrix[3][2],
      .focus = dofSettings.focus_distance,
      .coc_scale = 0.25f * dofSettings.aperture * height *
                   fabsf(camera.projection_matrix[1][1]),
      .max_radius = dofSettings.max_blur * height};
  begin_target(cmd, w->post->scene[f].image, 0);
  draw(ctx, cmd, PASS_DOF, w->post->sets[f][SET_COMPOSED], w->swapChainExtent,
       w->post->scene[f].view, VK_NULL_HANDLE, &push, sizeof(push));
  end_target(cmd, w->post->scene[f].image, 0, 1);
}

static void record_bloom(VulkanContext *ctx, ObsWindow *w, VkCommandBuffer cmd,
                         int source) {
  struct ObsPost *post = w->post;
  const uint32_t f = ctx->currentFrame, levels = post->bloom_levels;
  const VkImage image = post->bloom[f].image;
  for (uint32_t l = 0; l < levels; ++l) {
    const BloomPush push = {.first = l == 0};
    begin_target(cmd, image, l);
    draw(ctx, cmd, PASS_DOWN, post->sets[f][l ? SET_BLOOM + l - 1 : (uint32_t)source],
         level_extent(w, l), post->bloom_level[f][l], VK_NULL_HANDLE, &push,
         sizeof(push));
    end_target(cmd, image, l, 1);
  }

  /* The coarsest level doubles as the exposure meter. */
  const VkExtent2D coarse = level_extent(w, levels - 1);
  post->metered[f] = 0;
  if (postSettings.auto_exposure &&
      coarse.width * coarse.height <= METER_TEXELS) {
    VkImageMemoryBarrier b = transition(
        image, VK_IMAGE_ASPECT_COLOR_BIT, levels - 1, 1, READ_LAYOUT,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0, VK_ACCESS_TRANSFER_READ_BIT);
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                         &b);
    const VkBufferImageCopy copy = {
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, levels - 1, 0, 1},
        .imageExtent = {coarse.width, coarse.height, 1}};
    vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           post->meter[f].buffer, 1, &copy);
    b = transition(image, VK_IMAGE_ASPECT_COLOR_BIT, levels - 1, 1,
                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, READ_LAYOUT, 0,
                   VK_ACCESS_SHADER_READ_BIT);
    const VkBufferMemoryBarrier host = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = post->meter[f].buffer,
        .size = VK_WHOLE_SIZE};
    vkCmdPipelineBarrier(
        cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 0,
        NULL, 1, &host, 1, &b);
    post->metered[f] = coarse.width * coarse.height;
  }

  for (uint32_t l = levels - 1; l-- > 0;) {
    const VkImageMemoryBarrier b =
        transition(image, VK_IMAGE_ASPECT_COLOR_BIT, l, 1, READ_LAYOUT,
                   DRAW_LAYOUT, 0, COLOR_ACCESS);
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, COLOR_STAGE,
                         0, 0, NULL, 0, NULL, 1, &b);
    const BloomPush push = {.up = 1, .spread = 0.62f};
    draw(ctx, cmd, PASS_UP, post->sets[f][SET_BLOOM + l + 1], level_extent(w, l),
         post->bloom_level[f][l], VK_NULL_HANDLE, &push, sizeof(push));
    end_target(cmd, image, l, 1);
  }
}

void obs_post_record(VulkanContext *ctx, ObsWindow *w, VkCommandBuffer cmd,
                     uint32_t image_index) {
  struct ObsPost *post = w->post;
  if (!post)
    return;
  const uint32_t f = ctx->currentFrame;
  const VkAccessFlags depth_access =
      VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
      VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  const bool air = air_active(ctx), dof = dof_active(ctx);
  read_meter(post, f);
  read_focus(post, f);
  copy_focus(ctx, w, cmd);

  /* Multisample depth resolves happen in the colour output stage. */
  const VkImageMemoryBarrier depth_read = transition(
      w->depthImage[f], VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1,
      VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
      VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
      depth_access | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
      VK_ACCESS_SHADER_READ_BIT);
  vkCmdPipelineBarrier(cmd, DEPTH_STAGES | COLOR_STAGE,
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0,
                       NULL, 1, &depth_read);
  end_target(cmd, post->scene[f].image, 0, 1);

  /* Unused inputs still sit in bound sets; give them a valid layout. */
  const bool outline = post->selected;
  post->selected = false;
  const VkImageMemoryBarrier selection = transition(
      post->selection[f].image, VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1,
      outline ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
              : VK_IMAGE_LAYOUT_UNDEFINED,
      VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
      outline ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : 0,
      VK_ACCESS_SHADER_READ_BIT);
  vkCmdPipelineBarrier(cmd, DEPTH_STAGES, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                       0, 0, NULL, 0, NULL, 1, &selection);
  int source = SET_SCENE;
  if (air) {
    record_air(ctx, w, cmd);
    source = SET_COMPOSED;
  } else {
    begin_target(cmd, post->air[f].image, 0);
    end_target(cmd, post->air[f].image, 0, 1);
  }
  if (dof) {
    if (!air)
      copy_scene(w, cmd, f);
    record_dof(ctx, w, cmd);
    source = SET_SCENE;
  }
  if (postSettings.bloom > 0.0f || postSettings.auto_exposure) {
    record_bloom(ctx, w, cmd, source);
    post->blurs[f] = true;
  } else {
    begin_target(cmd, post->bloom[f].image, 0);
    end_target(cmd, post->bloom[f].image, 0, 1);
    post->blurs[f] = false;
    post->metered[f] = 0;
  }

  const TonemapPush push = {.exposure = exposure(),
                            .bloom = postSettings.bloom,
                            .vignette = postSettings.vignette,
                            .grain = postSettings.grain,
                            .curve = postSettings.curve,
                            .seed = (float)(s_frame++ & 63u),
                            .saturation = postSettings.saturation,
                            .dark = {postSettings.dark[0], postSettings.dark[1],
                                     postSettings.dark[2], postSettings.toning},
                            .bright = {postSettings.bright[0], postSettings.bright[1],
                                       postSettings.bright[2], postSettings.paint},
                            .outline =
                                outline ? fmaxf(1.5f, (float)w->swapChainExtent
                                                              .height /
                                                          640.0f)
                                        : 0.0f};
  const bool multisampled = ctx->rasterizationSamples != VK_SAMPLE_COUNT_1_BIT;
  begin_target(cmd, w->swapChainImages[image_index], 0);
  if (multisampled)
    begin_target(cmd, w->multisampleColorImage[f], 0);
  draw(ctx, cmd, PASS_TONEMAP, post->sets[f][source], w->swapChainExtent,
       multisampled ? w->multisampleColorView[f]
                    : w->swapChainImageViews[image_index],
       multisampled ? w->swapChainImageViews[image_index] : VK_NULL_HANDLE,
       &push, sizeof(push));

  VkImageMemoryBarrier done[3] = {
      transition(w->depthImage[f], VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1,
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                 VK_ACCESS_SHADER_READ_BIT,
                 depth_access | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT),
      transition(w->swapChainImages[image_index], VK_IMAGE_ASPECT_COLOR_BIT, 0, 1,
                 DRAW_LAYOUT, DRAW_LAYOUT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                 COLOR_ACCESS)};
  uint32_t count = 2;
  if (multisampled)
    done[count++] =
        transition(w->multisampleColorImage[f], VK_IMAGE_ASPECT_COLOR_BIT, 0, 1,
                   DRAW_LAYOUT, DRAW_LAYOUT,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, COLOR_ACCESS);
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | COLOR_STAGE,
                       DEPTH_STAGES | COLOR_STAGE, 0, 0, NULL, 0, NULL, count,
                       done);
}
