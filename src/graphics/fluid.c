/// fluid — tanks of real liquid: water, honey, lava and mercury, on the GPU
#include "fluid.h"
#include "fluid.comp.spv.h"
#include "fluid_tank.frag.spv.h"
#include "fluid_tank.vert.spv.h"
#include "gpu_util.h"
#include "vulkan_setup.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/// State

enum { NX = 64, NY = 36, NZ = 16, CELLS = NX * NY * NZ, VOXELS = CELLS * 8, MOST = 110592, FIELDS = 18 };
enum { INIT, CLEAR, GATHER, FACES, VISCOUS, SPARE, SOLVE, PROJECT, MOVE, WIPE, SPLAT, BLUR_X, BLUR_Y, BLUR_Z };
#define TANKS OBS_FLUID_TANKS
#define STEP (1.0f / 120.0f)
#define ROUNDS 14 /* of the pressure solver, each red and black */
#define NEAR 13.0f
#define DRAWS (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)

typedef struct { /* mirrors Tank in fluid_common.glsl */
  float at[4], gravity[4], ball[4], ball_v[4], absorb[4], scatter[4], panel[4], room[4];
  int32_t count[4];
} GpuTank;
typedef struct {
  VkDeviceAddress tanks, parts, grid, voxels, heard;
  int32_t stage, turn;
} RunPush;
typedef struct { /* mirrors WaterPush in water_common.glsl */
  VkDeviceAddress body;
  float below, time, viewport[4], target[2];
  VkDeviceAddress tanks;
  float unused[8];
} DrawPush;
_Static_assert(sizeof(GpuTank) == 144 && sizeof(RunPush) == 48 && sizeof(DrawPush) == 80,
               "agrees with the shaders");

static struct {
  ObsFluidTank tank[TANKS];
  int count;
  bool again[TANKS], near;
  uint32_t hidden; /* tanks nobody can see stand still */
  struct {
    float radius, density, sunk, flow[3], entered;
    float surface; /* along `up`, wherever the ball has gone since it was measured */
    ObsFluidBall now;
    float sent[MAX_FRAMES_IN_FLIGHT][3];
  } ball[TANKS];
  float speed[TANKS], level[TANKS];
  float owed, clock;
  int steps, turn;

  bool tried, ready;
  VkDescriptorSetLayout store_layout, view_layout;
  VkPipelineLayout run, look;
  VkDescriptorPool pool;
  VkDescriptorSet store, view;
  VkSampler smooth;
  VkPipeline compute, draw;
  ObsGpuImage density;
  ObsGpuBuffer parts, grid, voxels, tanks[MAX_FRAMES_IN_FLIGHT], heard[MAX_FRAMES_IN_FLIGHT];
  int asked[MAX_FRAMES_IN_FLIGHT]; /* steps whose sums are there */
  float room_dark;
} s;

/// Tanks

int obs_fluid_open(const ObsFluidTank *tank) {
  if (!tank || s.count == TANKS)
    return -1;
  s.tank[s.count] = *tank;
  s.again[s.count] = true;
  return s.count++;
}
ObsFluidTank *obs_fluid_tank(int id) { return id >= 0 && id < s.count ? &s.tank[id] : NULL; }
ObsFluidTank *obs_fluid_tank_near(const float p[3]) {
  ObsFluidTank *best = NULL;
  float nearest = INFINITY;
  for (int i = 0; i < s.count; ++i) {
    const float away = hypotf(s.tank[i].at[0] + 0.96f - p[0], s.tank[i].at[2] + 0.24f - p[2]);
    if (away < nearest)
      nearest = away, best = &s.tank[i];
  }
  return best;
}
void obs_fluid_set_room(float light) { s.room_dark = 1.0f - fminf(fmaxf(light, 0.0f), 1.0f); }
void obs_fluid_reset(int id) {
  if (id >= 0 && id < s.count)
    s.again[id] = true, s.ball[id].radius = 0;
}
void obs_fluid_close(void) {
  s.count = 0;
  s.near = false;
  memset(s.ball, 0, sizeof(s.ball));
  memset(s.speed, 0, sizeof(s.speed));
}

void obs_fluid_drop(int id, float radius, float density) {
  if (id < 0 || id >= s.count || !(radius > 0) || !(density > 0))
    return;
  s.ball[id].radius = fminf(radius, 0.12f);
  s.ball[id].density = density;
  s.ball[id].sunk = s.ball[id].entered = 0;
  memset(s.ball[id].flow, 0, sizeof(s.ball[id].flow));
  s.ball[id].now = (ObsFluidBall){.at = {1.02f, 0.92f, 0.24f}};
}
bool obs_fluid_ball(int id, float at[3], float *entered) {
  if (id < 0 || id >= s.count || !(s.ball[id].radius > 0))
    return false;
  memcpy(at, s.ball[id].now.at, sizeof(s.ball[id].now.at));
  *entered = s.ball[id].entered;
  s.ball[id].entered = 0;
  return true;
}
float obs_fluid_level(int id) { return id >= 0 && id < s.count ? s.level[id] : 0; }
float obs_fluid_speed(int id) { return id >= 0 && id < s.count ? s.speed[id] : 0; }

float obs_fluid_ball_sunk(float r, float above) {
  const float d = fminf(fmaxf(above + r, 0), 2 * r);
  return d * d * (3 * r - d) / (4 * r * r * r);
}
/* How high a point is, against the pull; false where there is hardly any. */
static bool height_in(const ObsFluidTank *t, const float at[3], float *height) {
  const float *g = t->gravity, pull = sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
  *height = pull > 1 ? -(at[0] * g[0] + at[1] * g[1] + at[2] * g[2]) / pull : 0;
  return pull > 1;
}
void obs_fluid_ball_step(ObsFluidBall *b, float radius, float density, const ObsFluidTank *tank,
                         float sunk, const float flow[3], float seconds) {
  /* Archimedes, the liquid it has to push along, and drag, thick and fast. */
  const float share = tank->density / density, wet = fminf(fmaxf(sunk, 0), 1);
  const float heavy = 1.0f + 0.5f * wet * share;
  float past[3], fast = 0;
  for (int a = 0; a < 3; ++a) {
    past[a] = b->speed[a] - flow[a];
    fast += past[a] * past[a];
  }
  fast = sqrtf(fast);
  /* Bobbing makes waves, too small for the grid to carry off. */
  const float pull = sqrtf(tank->gravity[0] * tank->gravity[0] + tank->gravity[1] * tank->gravity[1] +
                           tank->gravity[2] * tank->gravity[2]);
  const float waves = 1.4f * wet * (1.0f - wet) * share * sqrtf(pull / radius) / heavy;
  const float drag = waves + wet * share * (0.375f * 0.47f * fast / radius +
                                    4.5f * tank->viscosity / (radius * radius)) / heavy;
  const float ease = 1.0f / (1.0f + drag * seconds);
  for (int a = 0; a < 3; ++a) {
    b->speed[a] = flow[a] * (1.0f - ease) + b->speed[a] * ease +
                  tank->gravity[a] * (1.0f - wet * share) / heavy * seconds;
    b->at[a] += b->speed[a] * seconds;
    const float lo = OBS_FLUID_CELL + radius, hi = OBS_FLUID_SIZE[a] - OBS_FLUID_CELL - radius;
    if (b->at[a] < lo || b->at[a] > hi) {
      b->at[a] = b->at[a] < lo ? lo : hi;
      b->speed[a] *= -0.25f;
    }
  }
}

void obs_fluid_advance(float seconds, const float eye[3]) {
  s.near = false;
  s.steps = 0;
  for (int i = 0; i < s.count; ++i)
    s.near |= hypotf(s.tank[i].at[0] + 0.96f - eye[0], s.tank[i].at[2] + 0.24f - eye[2]) < NEAR;
  if (!s.near || !(seconds > 0))
    return;
  /* A slow frame gives slow liquid, rather than a slower frame still. */
  s.owed = fminf(s.owed + seconds, 3.0f * STEP);
  while (s.owed >= STEP)
    s.owed -= STEP, ++s.steps;
  s.clock = fmodf(s.clock + seconds, 3600.0f);
  for (int i = 0; i < s.count; ++i)
    for (int k = 0; k < s.steps && s.ball[i].radius > 0; ++k) {
      /* What the GPU saw is frames old: a lift that late would drive the ball
       * up and down for ever. The surface has moved less than the ball. */
      float sunk = s.ball[i].sunk, height;
      if (sunk > 0 && height_in(&s.tank[i], s.ball[i].now.at, &height))
        sunk = obs_fluid_ball_sunk(s.ball[i].radius, s.ball[i].surface - height);
      obs_fluid_ball_step(&s.ball[i].now, s.ball[i].radius, s.ball[i].density, &s.tank[i], sunk,
                          s.ball[i].flow, STEP);
    }
}

/// Resources

static bool make_layouts(VulkanContext *ctx, VkDescriptorSetLayout scene_set) {
  const VkDescriptorType kinds[2] = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                     VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER};
  const VkShaderStageFlags seen[2] = {VK_SHADER_STAGE_COMPUTE_BIT, VK_SHADER_STAGE_FRAGMENT_BIT};
  VkDescriptorSetLayout *made[2] = {&s.store_layout, &s.view_layout};
  VkDescriptorPoolSize sizes[2];
  for (int i = 0; i < 2; ++i) {
    const VkDescriptorSetLayoutBinding b = {0, kinds[i], 1, seen[i], NULL};
    const VkDescriptorSetLayoutCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &b};
    sizes[i] = (VkDescriptorPoolSize){kinds[i], 1};
    if (vkCreateDescriptorSetLayout(ctx->device, &info, NULL, made[i]) != VK_SUCCESS)
      return false;
  }
  const VkDescriptorSetLayout sets[4] = {ctx->descriptorSetLayout, scene_set, ctx->lightingSetLayout,
                                         s.view_layout};
  const VkPushConstantRange run = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RunPush)};
  const VkPushConstantRange look = {DRAWS, 0, sizeof(DrawPush)};
  const VkPipelineLayoutCreateInfo layouts[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
       .pSetLayouts = &s.store_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &run},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 4,
       .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &look}};
  const VkDescriptorPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                           .maxSets = 2, .poolSizeCount = 2, .pPoolSizes = sizes};
  if (vkCreatePipelineLayout(ctx->device, &layouts[0], NULL, &s.run) != VK_SUCCESS ||
      vkCreatePipelineLayout(ctx->device, &layouts[1], NULL, &s.look) != VK_SUCCESS ||
      vkCreateDescriptorPool(ctx->device, &pool, NULL, &s.pool) != VK_SUCCESS)
    return false;
  const VkDescriptorSetLayout both[2] = {s.store_layout, s.view_layout};
  VkDescriptorSet got[2];
  const VkDescriptorSetAllocateInfo want = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                            .descriptorPool = s.pool, .descriptorSetCount = 2,
                                            .pSetLayouts = both};
  if (vkAllocateDescriptorSets(ctx->device, &want, got) != VK_SUCCESS)
    return false;
  s.store = got[0];
  s.view = got[1];
  const VkSamplerAddressMode clamp = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  const VkSamplerCreateInfo sampler = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                       .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
                                       .addressModeU = clamp, .addressModeV = clamp, .addressModeW = clamp};
  return vkCreateSampler(ctx->device, &sampler, NULL, &s.smooth) == VK_SUCCESS;
}

/* A hundred megabytes, so not before somebody comes near. */
static bool prepare(VulkanContext *ctx) {
  if (s.tried)
    return s.ready;
  s.tried = true;
  bool ok = obs_gpu_volume_target_create(ctx, (const uint32_t[3]){NX * 2, NY * 2, NZ * 2 * TANKS},
                                         VK_FORMAT_R16G16B16A16_SFLOAT,
                                         VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                             VK_IMAGE_USAGE_TRANSFER_DST_BIT, &s.density) &&
            obs_gpu_buffer_create_local(ctx, (VkDeviceSize)MOST * TANKS * 80, &s.parts) &&
            obs_gpu_buffer_create_local(ctx, (VkDeviceSize)CELLS * TANKS * FIELDS * 4, &s.grid) &&
            obs_gpu_buffer_create_local(ctx, (VkDeviceSize)VOXELS * TANKS * 6 * 4, &s.voxels);
  for (int f = 0; ok && f < MAX_FRAMES_IN_FLIGHT; ++f) {
    ok = obs_gpu_buffer_create(ctx, sizeof(GpuTank) * TANKS, &s.tanks[f]) &&
         obs_gpu_buffer_create(ctx, 8 * sizeof(int32_t) * TANKS, &s.heard[f]);
    if (ok)
      memset(s.heard[f].mapped, 0, 8 * sizeof(int32_t) * TANKS);
  }
  if (!ok) {
    fprintf(stderr, "Fluids are unavailable: no memory for them\n");
    return false;
  }
  VkCommandBuffer cmd = beginSingleTimeCommands(ctx->device, ctx->commandPool);
  const VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                                  .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                  .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                                  .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                  .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                  .image = s.density.image,
                                  .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0,
                       NULL, 0, NULL, 1, &b);
  vkCmdClearColorImage(cmd, s.density.image, VK_IMAGE_LAYOUT_GENERAL, &(VkClearColorValue){0}, 1,
                       &b.subresourceRange);
  vkCmdFillBuffer(cmd, s.grid.buffer, 0, VK_WHOLE_SIZE, 0);
  vkCmdFillBuffer(cmd, s.parts.buffer, 0, VK_WHOLE_SIZE, 0);
  endSingleTimeCommands(ctx->device, ctx->commandPool, ctx->graphicsQueue, cmd);
  const VkDescriptorImageInfo image = {s.smooth, s.density.view, VK_IMAGE_LAYOUT_GENERAL};
  const VkWriteDescriptorSet writes[2] = {
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = s.store, .descriptorCount = 1,
       .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &image},
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = s.view, .descriptorCount = 1,
       .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &image}};
  vkUpdateDescriptorSets(ctx->device, 2, writes, 0, NULL);
  s.ready = true;
  return true;
}

void obs_fluid_pipeline_create(VulkanContext *ctx, VkDescriptorSetLayout scene_set) {
  if (!s.look && !make_layouts(ctx, scene_set)) {
    fprintf(stderr, "Fluids are unavailable\n");
    return;
  }
  const VkShaderModule modules[2] = {
      obs_gpu_shader(ctx, fluid_tank_vert_spv, sizeof(fluid_tank_vert_spv)),
      obs_gpu_shader(ctx, fluid_tank_frag_spv, sizeof(fluid_tank_frag_spv))};
  VkPipelineShaderStageCreateInfo stages[2];
  for (int i = 0; i < 2; ++i)
    stages[i] = (VkPipelineShaderStageCreateInfo){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT,
        .module = modules[i], .pName = "main"};
  s.draw = obs_gpu_pipeline_create(ctx, &(ObsGpuPipelineDesc){.stages = stages, .stage_count = 2,
                                                              .layout = s.look, .depth = true,
                                                              .name = "Tanks of liquid"});
  for (int i = 0; i < 2; ++i)
    if (modules[i])
      vkDestroyShaderModule(ctx->device, modules[i], NULL);
  s.compute = obs_gpu_compute_create(ctx, s.run, fluid_comp_spv, sizeof(fluid_comp_spv), "Liquids");
}
void obs_fluid_pipeline_destroy(VulkanContext *ctx) {
  VkPipeline *all[] = {&s.draw, &s.compute};
  for (int i = 0; i < 2; ++i) {
    if (*all[i])
      vkDestroyPipeline(ctx->device, *all[i], NULL);
    *all[i] = VK_NULL_HANDLE;
  }
}
void obs_fluid_shutdown(VulkanContext *ctx) {
  obs_fluid_pipeline_destroy(ctx);
  obs_gpu_image_destroy(ctx, &s.density);
  obs_gpu_buffer_destroy(ctx, &s.parts);
  obs_gpu_buffer_destroy(ctx, &s.grid);
  obs_gpu_buffer_destroy(ctx, &s.voxels);
  for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
    obs_gpu_buffer_destroy(ctx, &s.tanks[f]);
    obs_gpu_buffer_destroy(ctx, &s.heard[f]);
  }
  if (s.smooth)
    vkDestroySampler(ctx->device, s.smooth, NULL);
  if (s.pool)
    vkDestroyDescriptorPool(ctx->device, s.pool, NULL);
  if (s.run)
    vkDestroyPipelineLayout(ctx->device, s.run, NULL);
  if (s.look)
    vkDestroyPipelineLayout(ctx->device, s.look, NULL);
  if (s.store_layout)
    vkDestroyDescriptorSetLayout(ctx->device, s.store_layout, NULL);
  if (s.view_layout)
    vkDestroyDescriptorSetLayout(ctx->device, s.view_layout, NULL);
  memset(&s, 0, sizeof(s));
}

/// Every frame

void obs_fluid_set_hidden(uint32_t which) {
  static int all = -1; /* OBSIDIAN_TANKS_AWAKE: to measure those one is not looking at */
  if (all < 0)
    all = getenv("OBSIDIAN_TANKS_AWAKE") != NULL;
  s.hidden = all ? 0 : which;
}
bool obs_fluid_visible(void) {
  return s.count && ~s.hidden & ((1u << s.count) - 1) && s.near && s.draw && s.compute;
}

/* This slot's last frame is done: hear what the liquid did to the ball. */
static void listen(uint32_t f) {
  int32_t *r = s.heard[f].mapped;
  for (int i = 0; s.asked[f] && i < s.count; ++i, r += 8) {
    if (s.hidden >> i & 1)
      continue;
    s.speed[i] = r[5] > 0 ? (float)r[6] / (100.0f * (float)r[5]) : 0;
    s.level[i] = (float)r[5] / (float)(s.asked[f] * (NX - 2) * (NY - 2) * (NZ - 2));
    if (!(s.ball[i].radius > 0) || r[4] <= 0)
      continue;
    const float sunk = (float)r[3] / (float)r[4];
    if (sunk > 0.05f && s.ball[i].sunk <= 0.05f)
      s.ball[i].entered = fmaxf(-s.ball[i].now.speed[1], s.ball[i].entered);
    s.ball[i].sunk = sunk;
    /* The shell it was counted in is wet in proportion to its depth. */
    float height;
    if (height_in(&s.tank[i], s.ball[i].sent[f], &height))
      s.ball[i].surface = height + (2 * sunk - 1) * (s.ball[i].radius + 0.8f * OBS_FLUID_CELL);
    for (int a = 0; a < 3; ++a)
      s.ball[i].flow[a] = r[3] > 0 ? (float)r[a] / (1000.0f * (float)r[3]) : 0;
  }
  memset(s.heard[f].mapped, 0, 8 * sizeof(int32_t) * TANKS);
  s.asked[f] = 0;
}

static void write_tanks(uint32_t f) {
  GpuTank *out = s.tanks[f].mapped;
  for (int i = 0; i < s.count; ++i)
    memcpy(s.ball[i].sent[f], s.ball[i].now.at, sizeof(s.ball[i].now.at));
  for (int i = 0; i < TANKS; ++i) {
    const ObsFluidTank *t = &s.tank[i];
    GpuTank g = {0};
    if (i < s.count) {
      memcpy(g.at, t->at, sizeof(t->at));
      g.at[3] = t->lit_north;
      memcpy(g.gravity, t->gravity, sizeof(t->gravity));
      g.gravity[3] = t->viscosity;
      for (int a = 0; a < 3; ++a) {
        g.ball[a] = s.ball[i].now.at[a] / OBS_FLUID_CELL;
        g.ball_v[a] = s.ball[i].now.speed[a];
        g.absorb[a] = t->absorb[a];
        g.scatter[a] = t->scatter[a];
        g.panel[a] = t->panel[a] * (1.0f - fminf(fmaxf(t->unlit, 0), 1));
      }
      g.ball[3] = s.ball[i].radius / OBS_FLUID_CELL;
      g.ball_v[3] = s.clock;
      g.absorb[3] = (float)t->kind;
      g.scatter[3] = fminf(fmaxf(t->pour, 0), 1) * 0.06f;
      g.panel[3] = STEP;
      g.room[0] = 1.0f - s.room_dark;
      const float whole = (float)((NX - 2) * (NY - 2) * (NZ - 2) * 8);
      g.count[0] = (int32_t)fminf(fmaxf(t->fill, 0) * whole, (float)MOST);
      g.count[1] = s.again[i];
      g.count[2] = !(s.hidden >> i & 1);
      g.count[3] = s.turn;
    }
    out[i] = g;
  }
}

static void barrier(VkCommandBuffer cmd, VkPipelineStageFlags from, VkPipelineStageFlags to,
                    VkAccessFlags next) {
  vkCmdPipelineBarrier(cmd, from, to, 0, 1,
                       &(VkMemoryBarrier){.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                                          .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT |
                                                           VK_ACCESS_SHADER_READ_BIT,
                                          .dstAccessMask = next},
                       0, NULL, 0, NULL);
}

static void run(VkCommandBuffer cmd, RunPush *push, int stage, int turn, uint32_t items) {
  const VkPipelineStageFlags c = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
  push->stage = stage;
  push->turn = turn;
  vkCmdPushConstants(cmd, s.run, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(*push), push);
  vkCmdDispatch(cmd, (items + 63) / 64, TANKS, 1);
  barrier(cmd, c, c, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
}

void obs_fluid_simulate(VulkanContext *ctx, VkCommandBuffer cmd) {
  if (!obs_fluid_visible() || !prepare(ctx))
    return;
  const uint32_t f = ctx->currentFrame;
  listen(f);
  ++s.turn;
  write_tanks(f);
  uint32_t most = 0;
  bool thick = false, again = false;
  for (int i = 0; i < s.count; ++i) {
    if (s.hidden >> i & 1)
      continue;
    const uint32_t n = (uint32_t)((GpuTank *)s.tanks[f].mapped)[i].count[0];
    most = n > most ? n : most;
    thick |= s.tank[i].viscosity > 1.0e-4f;
    again |= s.again[i];
  }
  if (!s.steps && !again)
    return;
  RunPush push = {s.tanks[f].address, s.parts.address, s.grid.address, s.voxels.address,
                  s.heard[f].address, 0, 0};
  const VkPipelineStageFlags c = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.compute);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.run, 0, 1, &s.store, 0, NULL);
  barrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | c, c,
          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
  if (again)
    run(cmd, &push, INIT, 0, most);
  for (int k = 0; k < (s.steps ? s.steps : 1); ++k) {
    run(cmd, &push, CLEAR, 0, CELLS);
    run(cmd, &push, GATHER, 0, most);
    run(cmd, &push, FACES, 0, CELLS);
    for (int i = 0; thick && i < 9; ++i)
      run(cmd, &push, VISCOUS, i, CELLS);
    run(cmd, &push, SPARE, 0, CELLS);
    for (int i = 0; i < ROUNDS * 2; ++i)
      run(cmd, &push, SOLVE, i & 1, CELLS);
    run(cmd, &push, PROJECT, 0, CELLS);
    run(cmd, &push, MOVE, k, most);
  }
  run(cmd, &push, WIPE, 0, VOXELS);
  run(cmd, &push, SPLAT, 0, most);
  run(cmd, &push, BLUR_X, 0, VOXELS);
  run(cmd, &push, BLUR_Y, 0, VOXELS);
  run(cmd, &push, BLUR_Z, 0, VOXELS);
  barrier(cmd, c, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT,
          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_HOST_READ_BIT);
  for (int i = 0; i < s.count; ++i)
    s.again[i] = s.again[i] && s.hidden >> i & 1;
  s.asked[f] = s.steps ? s.steps : 1;
  s.steps = 0; /* another window shows the same moment */
}

void obs_fluid_draw(VulkanContext *ctx, VkCommandBuffer cmd, const VkDescriptorSet sets[3],
                    const float viewport[4], const float target[2]) {
  if (!obs_fluid_visible() || !s.ready)
    return;
  const VkDescriptorSet all[4] = {sets[0], sets[1], sets[2], s.view};
  DrawPush push = {.tanks = s.tanks[ctx->currentFrame].address, .time = s.clock};
  memcpy(push.viewport, viewport, sizeof(push.viewport));
  memcpy(push.target, target, sizeof(push.target));
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.draw);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.look, 0, 4, all, 0, NULL);
  vkCmdPushConstants(cmd, s.look, DRAWS, 0, sizeof(push), &push);
  obs_profile_count_draw(ctx, 1, 36 * TANKS, 0);
  vkCmdDraw(cmd, 36 * TANKS, 1, 0, 0);
}
