/// grass — GPU-generated blades over a height grid
#include "grass.h"
#include "gpu_util.h"
#include "grass.frag.spv.h"
#include "grass.mesh.spv.h"
#include "grass.task.spv.h"
#include "vulkan_setup.h"
#include <math.h>
#include <stdio.h>

#define PATCH_SIZE 0.5f
#define GRASS_STAGES                                                           \
  (VK_SHADER_STAGE_TASK_BIT_EXT | VK_SHADER_STAGE_MESH_BIT_EXT |               \
   VK_SHADER_STAGE_FRAGMENT_BIT)

bool grassEnabled = true;

/* Mirrors the push block in shaders/grass_common.glsl. */
typedef struct {
  VkDeviceAddress grid;
  float origin[2];
  float cell, patch_size;
  uint32_t nx, nz;
  uint32_t patches_x, patches_z;
  float blade_height, blade_width;
  float time;
  uint32_t colors[3]; /* foot, middle, tip; square roots, eight bits each */
  float wind[4];    /* direction x, z; strength */
  float visitor[4]; /* xyz, radius */
} GrassPush;
_Static_assert(sizeof(GrassPush) == 96, "grass push constant layout");

static ObsGpuBuffer s_grid;
static GrassPush s_push = {.wind = {0.8f, 0.6f, 0.45f, 0.0f}};
static VkPipelineLayout s_layout;
static VkPipeline s_pipeline;

/// Field

bool obs_grass_set_field(VulkanContext *ctx, const ObsGrassField *field) {
  if (!field || !field->heights || field->nx < 2 || field->nz < 2 ||
      field->nx > 4096 || field->nz > 4096 || !(field->cell > 0.0f))
    return false;
  ObsGpuBuffer grid;
  const size_t count = (size_t)field->nx * field->nz;
  if (!obs_gpu_buffer_create(ctx, count * 2 * sizeof(float), &grid))
    return false;
  float *samples = grid.mapped;
  for (size_t i = 0; i < count; ++i) {
    samples[2 * i] = field->heights[i];
    samples[2 * i + 1] = field->cover ? field->cover[i] : 1.0f;
  }
  if (s_grid.buffer) {
    vkDeviceWaitIdle(ctx->device);
    obs_gpu_buffer_destroy(ctx, &s_grid);
  }
  s_grid = grid;
  s_push.grid = grid.address;
  s_push.origin[0] = field->origin[0];
  s_push.origin[1] = field->origin[1];
  s_push.cell = field->cell;
  s_push.patch_size = PATCH_SIZE;
  s_push.nx = field->nx;
  s_push.nz = field->nz;
  s_push.patches_x =
      (uint32_t)((float)(field->nx - 1) * field->cell / PATCH_SIZE);
  s_push.patches_z =
      (uint32_t)((float)(field->nz - 1) * field->cell / PATCH_SIZE);
  s_push.blade_height = field->blade_height;
  s_push.blade_width = field->blade_width;
  const float *colors[3] = {field->foot, field->middle, field->tip};
  for (int i = 0; i < 3; ++i) {
    s_push.colors[i] = 0;
    for (int k = 0; k < 3; ++k)
      s_push.colors[i] |= (uint32_t)lroundf(255.0f * sqrtf(fminf(fmaxf(colors[i][k], 0.0f), 1.0f)))
                          << (8 * k);
  }
  return true;
}

void obs_grass_set_wind(float x, float z, float strength) {
  const float length = hypotf(x, z);
  if (length > 1.0e-5f) {
    s_push.wind[0] = x / length;
    s_push.wind[1] = z / length;
  }
  s_push.wind[2] = strength;
}

void obs_grass_set_visitor(const vec3 position, float radius) {
  for (int i = 0; i < 3; ++i)
    s_push.visitor[i] = position[i];
  s_push.visitor[3] = radius;
}

void obs_grass_advance(float delta_time) {
  s_push.time = fmodf(s_push.time + delta_time, 3600.0f);
}

/// Pipeline

void obs_grass_pipeline_create(VulkanContext *ctx) {
  if (!s_layout) {
    const VkDescriptorSetLayout sets[4] = {
        ctx->descriptorSetLayout, ctx->bindlessSetLayout, ctx->bindlessSetLayout,
        ctx->lightingSetLayout};
    const VkPushConstantRange range = {GRASS_STAGES, 0, sizeof(GrassPush)};
    const VkPipelineLayoutCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 4,
        .pSetLayouts = sets,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &range};
    if (vkCreatePipelineLayout(ctx->device, &info, NULL, &s_layout) !=
        VK_SUCCESS)
      return;
  }
  const VkShaderModule modules[3] = {
      obs_gpu_shader(ctx, grass_task_spv, sizeof(grass_task_spv)),
      obs_gpu_shader(ctx, grass_mesh_spv, sizeof(grass_mesh_spv)),
      obs_gpu_shader(ctx, grass_frag_spv, sizeof(grass_frag_spv))};
  const VkShaderStageFlagBits stage[3] = {VK_SHADER_STAGE_TASK_BIT_EXT,
                                          VK_SHADER_STAGE_MESH_BIT_EXT,
                                          VK_SHADER_STAGE_FRAGMENT_BIT};
  VkPipelineShaderStageCreateInfo stages[3];
  for (int i = 0; i < 3; ++i)
    stages[i] = (VkPipelineShaderStageCreateInfo){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = stage[i],
        .module = modules[i],
        .pName = "main"};
  s_pipeline =
      obs_gpu_pipeline_create(ctx, &(ObsGpuPipelineDesc){.stages = stages,
                                                         .stage_count = 3,
                                                         .layout = s_layout,
                                                         .depth = true,
                                                         .coarse = true,
                                                         .name = "Grass"});
  if (!s_pipeline)
    fprintf(stderr, "Grass pipeline unavailable; fields will not be drawn\n");
  for (int i = 0; i < 3; ++i)
    if (modules[i])
      vkDestroyShaderModule(ctx->device, modules[i], NULL);
}

void obs_grass_pipeline_destroy(VulkanContext *ctx) {
  if (s_pipeline)
    vkDestroyPipeline(ctx->device, s_pipeline, NULL);
  s_pipeline = VK_NULL_HANDLE;
}

void obs_grass_shutdown(VulkanContext *ctx) {
  obs_grass_pipeline_destroy(ctx);
  if (s_layout)
    vkDestroyPipelineLayout(ctx->device, s_layout, NULL);
  s_layout = VK_NULL_HANDLE;
  obs_gpu_buffer_destroy(ctx, &s_grid);
}

/// Drawing

void obs_grass_draw(VulkanContext *ctx, VkCommandBuffer cmd, uint32_t view) {
  if (!grassEnabled || !s_grid.buffer || !s_pipeline ||
      !pfnCmdDrawMeshTasksEXT)
    return;
  const VkDescriptorSet sets[4] = {
      ctx->descriptorSets[ctx->currentFrame][view], ctx->bindlessSet,
      ctx->bindlessSet, ctx->lightingSets[ctx->currentFrame]};
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pipeline);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s_layout, 0, 4,
                          sets, 0, NULL);
  vkCmdPushConstants(cmd, s_layout, GRASS_STAGES, 0, sizeof(s_push), &s_push);
  /* One workgroup tests 8 x 4 patches. */
  const uint32_t groups_x = (s_push.patches_x + 7) / 8;
  const uint32_t groups_z = (s_push.patches_z + 3) / 4;
  obs_profile_count_mesh_tasks(ctx, groups_x, groups_z, 1);
  pfnCmdDrawMeshTasksEXT(cmd, groups_x, groups_z, 1);
}
