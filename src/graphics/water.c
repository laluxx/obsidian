/// water — pools and seas: waves, light through them, and the view from below
#include "shading_rate.h"
#include "water.h"
#include "fluid.h"
#include "gpu_util.h"
#include "post.h"
#include "sea.comp.spv.h"
#include "spray.h"
#include "surf.h"
#include "vulkan_setup.h"
#include "water.frag.spv.h"
#include "water.vert.spv.h"
#include "water_caustic.frag.spv.h"
#include "water_caustic.vert.spv.h"
#include "water_fall.frag.spv.h"
#include "water_fall.vert.spv.h"
#include "water_shore.frag.spv.h"
#include "water_box.frag.spv.h"
#include "water_box.vert.spv.h"
#include "water_spray.frag.spv.h"
#include "water_spray.vert.spv.h"
#include "water_under.frag.spv.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern unsigned char post_vert_spv[]; /* post.c holds it */
extern unsigned int post_vert_spv_len;

/// State

#define N 256u          /* agrees with sea.comp */
#define CASCADES 3u
#define MIPS 9u
#define CAUSTIC 512u
#define BODIES (OBS_WATER_POOLS + 1u) /* the sea is the last */
#define SEA_BODY OBS_WATER_POOLS
#define MOST_CELLS (256u * 256u)
#define SWELLS 48u      /* waves the CPU knows about */
#define CAUSTIC_GRID 256u
#define SEA_QUADS (384u * 220u) /* agrees with water.vert */
#define STAGES (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
#define GRAVITY 9.81f
#define TAU 6.28318531f

/* Sizes that never line up, so that no eye finds the repeat. */
static const float TILES[CASCADES] = {137.0f, 23.7f, 5.3f};

typedef struct { float re, im; } Pair;
typedef struct { Pair a, b; float k[2], rate, pad; } Seed;
typedef struct { /* mirrors Body in water_common.glsl */
  float bounds[4], shape[4], absorb[4], scatter[4];
  int32_t grid[4];
  float tiles[4], bed[4];
  int32_t bed_size[4];
  float sun[4], room[4], spring[4];
  VkDeviceAddress cells, floor;
} Body;
typedef struct {
  VkDeviceAddress body;
  float below, time;
  float viewport[4], target[2], spare[2];
  float from[4], way[4]; /* of falling water */
} WaterPush;
typedef struct {
  VkDeviceAddress seeds, work, foam;
  int32_t stage;
  float time, dt, chop;
} SeaPush;
_Static_assert(sizeof(Body) == 192 && sizeof(WaterPush) == 80 && sizeof(SeaPush) == 40,
               "agrees with the shaders");

typedef struct {
  ObsPool *pool;
  ObsWaterLook look;
  float room[4];
  ObsGpuBuffer cells[MAX_FRAMES_IN_FLIGHT];
} Pool;

bool waterEnabled = true;
/* What may be hidden: pools, what they shine on, falls, tanks. A bit for each. */
enum { SHINE = OBS_WATER_POOLS, FALLING = SHINE + OBS_WATER_POOLS, TANK = FALLING + OBS_WATER_FALLS, PLACES = TANK + OBS_FLUID_TANKS };
_Static_assert(PLACES <= 32, "a bit for each");
#define REACH 7.0f /* metres light goes off the water, as in water_shore.frag */
#define PATIENCE 45 /* frames for which a tank nobody looks at still moves */

static struct {
  Pool pools[OBS_WATER_POOLS];
  ObsWaterFall falls[OBS_WATER_FALLS];
  bool has_sea, seeded;
  ObsSea sea;
  struct { float k[2], rate, height, phase; } swell[SWELLS];
  float time, step;
  float *bed;
  uint32_t bed_nx, bed_nz;
  float bed_origin[2], bed_cell;

  bool tried, ready;
  VkDescriptorSetLayout set_layout, sea_layout;
  VkPipelineLayout layout, compute;
  VkDescriptorPool pool_of_sets;
  VkDescriptorSet set, sea_set;
  VkSampler smooth, exact, tiled;
  VkPipeline surface, under, caustics, waves, falling, spray, shore, box;
  VkQueryPool sight;
  uint32_t asked[MAX_FRAMES_IN_FLIGHT], away[MAX_FRAMES_IN_FLIGHT], hidden; /* away: behind the eye, and not near it */
  uint8_t unseen[OBS_FLUID_TANKS];
  ObsWaterSight count;
  ObsGpuImage color, depth, wave, slope, caustic;
  VkImageView wave_store, slope_store, caustic_layer[BODIES];
  VkExtent2D size; /* of color and depth */
  ObsGpuBuffer seeds[MAX_FRAMES_IN_FLIGHT], work, foam, floor, bodies[MAX_FRAMES_IN_FLIGHT], drops[MAX_FRAMES_IN_FLIGHT];
  uint32_t seeds_due; /* one bit for each frame slot */
  Seed *spectrum;
  bool waves_fresh;
} s;

/// Pools

int obs_water_add_pool(ObsPool *pool, const ObsWaterLook *look) {
  const ObsPoolDesc *d = pool ? obs_pool_desc(pool) : NULL;
  if (!d || d->columns * d->rows > MOST_CELLS)
    return -1;
  for (int i = 0; i < (int)OBS_WATER_POOLS; ++i)
    if (!s.pools[i].pool) {
      s.pools[i].pool = pool;
      s.pools[i].look = look ? *look : OBS_WATER_CLEAR;
      memcpy(s.pools[i].room, (float[]){-1e6f, -1e6f, 1e6f, 1e6f}, sizeof(s.pools[i].room));
      return i;
    }
  return -1;
}
void obs_water_remove_pool(int id) {
  if (id >= 0 && id < (int)OBS_WATER_POOLS)
    s.pools[id].pool = NULL; /* its buffers wait for the next */
}
void obs_water_set_room(int id, const float room[4]) {
  if (id >= 0 && id < (int)OBS_WATER_POOLS)
    memcpy(s.pools[id].room, room, sizeof(s.pools[id].room));
}
ObsWaterLook *obs_water_look(int id) {
  return id >= 0 && id < (int)OBS_WATER_POOLS && s.pools[id].pool ? &s.pools[id].look : NULL;
}

ObsWaterLook *obs_water_look_near(const float p[3]) {
  if (s.has_sea)
    return &s.sea.look;
  ObsWaterLook *best = NULL;
  float nearest = INFINITY;
  for (int i = 0; i < OBS_WATER_POOLS; ++i) {
    if (!s.pools[i].pool)
      continue;
    const ObsPoolDesc *d = obs_pool_desc(s.pools[i].pool);
    const float x = fmaxf(fmaxf(d->min[0] - p[0], p[0] - d->max[0]), 0.0f);
    const float z = fmaxf(fmaxf(d->min[1] - p[2], p[2] - d->max[1]), 0.0f);
    const float away = hypotf(x, z);
    if (away < nearest) {
      nearest = away;
      best = &s.pools[i].look;
    }
  }
  return best;
}

void obs_water_set_fall(int slot, const ObsWaterFall *fall) {
  if (slot >= 0 && slot < OBS_WATER_FALLS)
    s.falls[slot] = fall ? *fall : (ObsWaterFall){0};
}

/// Spectrum

static float normal_pair(uint32_t *state, float *other) {
  float u[2];
  for (int i = 0; i < 2; ++i) {
    *state ^= *state << 13;
    *state ^= *state >> 17;
    *state ^= *state << 5;
    u[i] = ((float)(*state >> 8) + 0.5f) / 16777216.0f;
  }
  const float r = sqrtf(-2.0f * logf(u[0]));
  *other = r * sinf(TAU * u[1]);
  return r * cosf(TAU * u[1]);
}

/* JONSWAP: what a wind of this strength raises over this much open water, as
 * energy for each square of wave number. */
static float energy(const ObsSea *sea, float kx, float kz) {
  const float k = hypotf(kx, kz);
  const float wind = fmaxf(sea->wind, 0.3f), fetch = sea->fetch > 0 ? sea->fetch : 60000.0f;
  const float w = sqrtf(GRAVITY * k + 7.4e-5f * k * k * k);
  const float slope = (GRAVITY + 2.2e-4f * k * k) / (2.0f * w); /* dw/dk */
  const float alpha = 0.076f * powf(wind * wind / (fetch * GRAVITY), 0.22f);
  const float peak = 22.0f * cbrtf(GRAVITY * GRAVITY / (wind * fetch));
  const float wide = w <= peak ? 0.07f : 0.09f;
  const float r = expf(-(w - peak) * (w - peak) / (2.0f * wide * wide * peak * peak));
  const float spectrum = alpha * GRAVITY * GRAVITY / powf(w, 5.0f) *
                         expf(-1.25f * powf(peak / w, 4.0f)) * powf(3.3f, r);
  /* Long waves follow the wind; short ones run every way. */
  const float along = (kx * sea->toward[0] + kz * sea->toward[1]) / k;
  const float stray = fminf(0.05f + 0.10f * fmaxf(w / peak - 1.0f, 0.0f), 0.55f);
  const float spread = (1.0f - stray) * (along > 0 ? along * along * 2.0f / 3.14159265f : 0.0f) +
                       stray / TAU;
  return spectrum * spread * slope / k * expf(-k * k * 4.0e-6f);
}

static void seed(void) {
  if (!s.spectrum)
    s.spectrum = calloc((size_t)CASCADES * N * N, sizeof(Seed));
  if (!s.spectrum)
    return;
  ObsSea wind = s.sea;
  if (!s.has_sea) /* pools still have a breath of wind on them */
    wind = (ObsSea){.wind = 5.0f, .toward = {0.8f, 0.6f}, .fetch = 3000.0f};
  Pair *h0 = calloc((size_t)N * N, sizeof(Pair));
  if (!h0)
    return;
  memset(s.swell, 0, sizeof(s.swell));
  for (uint32_t c = 0; c < CASCADES; ++c) {
    const float dk = TAU / TILES[c];
    const float from = c ? 6.0f * dk : 0.0f;
    const float to = c + 1 < CASCADES ? 6.0f * TAU / TILES[c + 1] : INFINITY;
    uint32_t random = 0x51AB7Eu + 977u * c;
    for (uint32_t j = 0; j < N; ++j)
      for (uint32_t i = 0; i < N; ++i) {
        float im;
        const float re = normal_pair(&random, &im);
        const float kx = ((float)i - N / 2) * dk, kz = ((float)j - N / 2) * dk;
        const float k = hypotf(kx, kz);
        Pair *h = &h0[j * N + i];
        *h = (Pair){0, 0};
        if (!i || !j || k < 0.5f * dk || k < from || k >= to)
          continue;
        /* exp(i(kx + wt)) runs against k. */
        const float size = sqrtf(energy(&wind, -kx, -kz) * dk * dk * 0.25f);
        *h = (Pair){re * size, im * size};
        const float height = 2.0f * hypotf(h->re, h->im);
        uint32_t least = 0;
        for (uint32_t m = 1; m < SWELLS; ++m)
          if (s.swell[m].height < s.swell[least].height)
            least = m;
        if (s.has_sea && height > s.swell[least].height) {
          s.swell[least].k[0] = kx;
          s.swell[least].k[1] = kz;
          s.swell[least].rate = sqrtf(GRAVITY * k + 7.4e-5f * k * k * k);
          s.swell[least].height = height;
          s.swell[least].phase = atan2f(h->im, h->re);
        }
      }
    for (uint32_t j = 0; j < N; ++j)
      for (uint32_t i = 0; i < N; ++i) {
        Seed *out = &s.spectrum[(c * N + j) * N + i];
        *out = (Seed){0};
        if (!i || !j)
          continue;
        const Pair a = h0[j * N + i], b = h0[(N - j) * N + (N - i)];
        const float kx = ((float)i - N / 2) * dk, kz = ((float)j - N / 2) * dk;
        const float k = hypotf(kx, kz);
        *out = (Seed){a, {b.re, -b.im}, {kx, kz}, sqrtf(GRAVITY * k + 7.4e-5f * k * k * k), 0};
      }
  }
  free(h0);
  s.seeded = true;
  s.seeds_due = (1u << MAX_FRAMES_IN_FLIGHT) - 1u;
}

/// Sea

void obs_water_set_sea(const ObsSea *sea) {
  if (!sea) {
    s.seeded = s.seeded && !s.has_sea;
    s.has_sea = false;
    return;
  }
  ObsSea next = *sea;
  const float length = hypotf(next.toward[0], next.toward[1]);
  next.toward[0] = length > 1e-5f ? next.toward[0] / length : 1.0f;
  next.toward[1] = length > 1e-5f ? next.toward[1] / length : 0.0f;
  if (!s.has_sea || next.wind != s.sea.wind || next.fetch != s.sea.fetch ||
      memcmp(next.toward, s.sea.toward, sizeof(next.toward)))
    s.seeded = false;
  s.has_sea = true;
  s.sea = next;
}
const ObsSea *obs_water_sea(void) { return s.has_sea ? &s.sea : NULL; }

bool obs_water_set_bed(VulkanContext *ctx, const float *heights, uint32_t nx, uint32_t nz,
                       const float origin[2], float cell) {
  if (s.floor.buffer) {
    vkDeviceWaitIdle(ctx->device);
    obs_gpu_buffer_destroy(ctx, &s.floor);
  }
  free(s.bed);
  s.bed = NULL;
  if (!heights)
    return true;
  if (nx < 2 || nz < 2 || nx > 4096 || nz > 4096 || !(cell > 0))
    return false;
  const size_t bytes = (size_t)nx * nz * sizeof(float);
  s.bed = malloc(bytes);
  if (!s.bed || !obs_gpu_buffer_create(ctx, bytes, &s.floor)) {
    free(s.bed);
    s.bed = NULL;
    return false;
  }
  memcpy(s.bed, heights, bytes);
  memcpy(s.floor.mapped, heights, bytes);
  s.bed_nx = nx;
  s.bed_nz = nz;
  s.bed_origin[0] = origin[0];
  s.bed_origin[1] = origin[1];
  s.bed_cell = cell;
  return true;
}

/* As bedDepth() and standing() in water_common.glsl. */
static float bed_depth(float x, float z) {
  if (!s.bed)
    return 60.0f;
  const float gx = (x - s.bed_origin[0]) / s.bed_cell, gz = (z - s.bed_origin[1]) / s.bed_cell;
  const float cx = fminf(fmaxf(gx, 0), (float)s.bed_nx - 1.001f);
  const float cz = fminf(fmaxf(gz, 0), (float)s.bed_nz - 1.001f);
  const uint32_t i = (uint32_t)cx, j = (uint32_t)cz;
  const float t = cx - (float)i, u = cz - (float)j;
  const float *h = &s.bed[j * s.bed_nx + i];
  const float ground = (h[0] * (1 - t) + h[1] * t) * (1 - u) +
                       (h[s.bed_nx] * (1 - t) + h[s.bed_nx + 1] * t) * u;
  return s.sea.level - ground + hypotf(gx - cx, gz - cz) * s.bed_cell * 0.25f;
}

float obs_water_sea_height(float x, float z) {
  if (!s.has_sea)
    return -INFINITY;
  float h = 0;
  for (uint32_t i = 0; i < SWELLS; ++i)
    h += s.swell[i].height * cosf(s.swell[i].k[0] * x + s.swell[i].k[1] * z +
                                  s.swell[i].rate * s.time + s.swell[i].phase);
  const float deep = bed_depth(x, z), a = fminf(fmaxf((deep + 0.1f) / 5.1f, 0), 1);
  const float whole = s.sea.height > 0 ? s.sea.height : 1.0f;
  return s.sea.level + h * whole * a * a * (3 - 2 * a) +
         (s.bed ? obs_surf(deep, x, z, s.time).height : 0.0f);
}

bool obs_water_breaker(float x, float z, float *roll, float *deep) {
  *deep = bed_depth(x, z);
  *roll = s.has_sea && s.bed ? obs_surf(*deep, x, z, s.time).roll : 0.0f;
  return *roll > 0.0f;
}

/// Everywhere

float obs_water_depth_at(const float p[3], int *pool) {
  for (int i = 0; i < (int)OBS_WATER_POOLS; ++i) {
    const ObsPool *q = s.pools[i].pool;
    if (!q || !obs_pool_over(q, p[0], p[2]) ||
        p[1] < obs_pool_desc(q)->level - obs_pool_desc(q)->depth - 0.5f)
      continue;
    if (pool)
      *pool = i;
    return obs_pool_height(q, p[0], p[2]) - p[1];
  }
  if (pool)
    *pool = -1;
  return obs_water_sea_height(p[0], p[2]) - p[1];
}

void obs_water_advance(float seconds) {
  s.step = fminf(fmaxf(seconds, 0.0f), 0.1f);
  s.time = fmodf(s.time + s.step, 7200.0f);
}

/// Resources

static void write_image(VulkanContext *ctx, VkDescriptorSet set, uint32_t binding,
                        VkDescriptorType type, VkSampler sampler, VkImageView view,
                        VkImageLayout layout) {
  const VkDescriptorImageInfo image = {sampler, view, layout};
  vkUpdateDescriptorSets(
      ctx->device, 1,
      &(VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                              .dstSet = set,
                              .dstBinding = binding,
                              .descriptorCount = 1,
                              .descriptorType = type,
                              .pImageInfo = &image},
      0, NULL);
}

static bool make_layouts(VulkanContext *ctx) {
  VkDescriptorSetLayoutBinding b[5];
  for (uint32_t i = 0; i < 5; ++i)
    b[i] = (VkDescriptorSetLayoutBinding){
        i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, STAGES, NULL};
  const VkDescriptorSetLayoutBinding out[2] = {
      {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
      {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL}};
  const VkDescriptorSetLayoutCreateInfo info[2] = {
      {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 5, .pBindings = b},
      {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = out}};
  if (vkCreateDescriptorSetLayout(ctx->device, &info[0], NULL, &s.set_layout) != VK_SUCCESS ||
      vkCreateDescriptorSetLayout(ctx->device, &info[1], NULL, &s.sea_layout) != VK_SUCCESS)
    return false;
  const VkDescriptorSetLayout sets[3] = {ctx->descriptorSetLayout, s.set_layout,
                                         ctx->lightingSetLayout};
  const VkPushConstantRange draw = {STAGES, 0, sizeof(WaterPush)};
  const VkPushConstantRange run = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(SeaPush)};
  const VkPipelineLayoutCreateInfo layouts[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 3,
       .pSetLayouts = sets, .pushConstantRangeCount = 1, .pPushConstantRanges = &draw},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
       .pSetLayouts = &s.sea_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &run}};
  if (vkCreatePipelineLayout(ctx->device, &layouts[0], NULL, &s.layout) != VK_SUCCESS ||
      vkCreatePipelineLayout(ctx->device, &layouts[1], NULL, &s.compute) != VK_SUCCESS)
    return false;
  const VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5},
                                         {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2}};
  const VkDescriptorPoolCreateInfo pool = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 2,
      .poolSizeCount = 2, .pPoolSizes = sizes};
  if (vkCreateDescriptorPool(ctx->device, &pool, NULL, &s.pool_of_sets) != VK_SUCCESS)
    return false;
  const VkDescriptorSetLayout both[2] = {s.set_layout, s.sea_layout};
  VkDescriptorSet made[2];
  const VkDescriptorSetAllocateInfo want = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = s.pool_of_sets,
      .descriptorSetCount = 2, .pSetLayouts = both};
  if (vkAllocateDescriptorSets(ctx->device, &want, made) != VK_SUCCESS)
    return false;
  s.set = made[0];
  s.sea_set = made[1];
  VkSamplerCreateInfo sampler = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                 .magFilter = VK_FILTER_LINEAR,
                                 .minFilter = VK_FILTER_LINEAR,
                                 .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
                                 .maxLod = VK_LOD_CLAMP_NONE};
  sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
  bool ok = vkCreateSampler(ctx->device, &sampler, NULL, &s.tiled) == VK_SUCCESS;
  sampler.addressModeU = sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  ok = ok && vkCreateSampler(ctx->device, &sampler, NULL, &s.smooth) == VK_SUCCESS;
  sampler.magFilter = sampler.minFilter = VK_FILTER_NEAREST;
  return ok && vkCreateSampler(ctx->device, &sampler, NULL, &s.exact) == VK_SUCCESS;
}

/* Everything but the pipelines, when water is first drawn: a scene without any
 * pays nothing. */
static bool prepare(VulkanContext *ctx) {
  if (s.tried)
    return s.ready;
  s.tried = true;
  const VkFormat half = VK_FORMAT_R16G16B16A16_SFLOAT;
  const VkImageUsageFlags kept = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  const VkDeviceSize texels = (VkDeviceSize)CASCADES * N * N;
  bool ok = obs_gpu_array_create(ctx, (VkExtent2D){N, N}, MIPS, CASCADES, half, kept, &s.wave) &&
            obs_gpu_array_create(ctx, (VkExtent2D){N, N}, MIPS, CASCADES, half, kept, &s.slope) &&
            obs_gpu_array_create(ctx, (VkExtent2D){CAUSTIC, CAUSTIC}, 1, BODIES,
                                 VK_FORMAT_R16_SFLOAT,
                                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_DST_BIT, &s.caustic) &&
            obs_gpu_buffer_create_local(ctx, texels * 2 * 4 * sizeof(float), &s.work) &&
            obs_gpu_buffer_create_local(ctx, texels * sizeof(float), &s.foam);
  const VkImage stored[2] = {s.wave.image, s.slope.image};
  VkImageView *views[2] = {&s.wave_store, &s.slope_store};
  for (int i = 0; ok && i < 2; ++i) {
    const VkImageViewCreateInfo view = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = stored[i],
        .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY, .format = half,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, CASCADES}};
    ok = vkCreateImageView(ctx->device, &view, NULL, views[i]) == VK_SUCCESS;
  }
  for (uint32_t i = 0; ok && i < BODIES; ++i)
    ok = obs_gpu_layer_view_create(ctx, s.caustic.image, VK_FORMAT_R16_SFLOAT, 0, i, 1,
                                   &s.caustic_layer[i]);
  for (int f = 0; ok && f < MAX_FRAMES_IN_FLIGHT; ++f)
    ok = obs_gpu_buffer_create(ctx, texels * sizeof(Seed), &s.seeds[f]) &&
         obs_gpu_buffer_create(ctx, BODIES * sizeof(Body), &s.bodies[f]);
  if (!ok) {
    fprintf(stderr, "Water is unavailable: its images could not be made\n");
    return false;
  }
  VkCommandBuffer cmd = beginSingleTimeCommands(ctx->device, ctx->commandPool);
  VkImageMemoryBarrier b[3];
  const VkImage images[3] = {s.wave.image, s.slope.image, s.caustic.image};
  for (int i = 0; i < 3; ++i)
    b[i] = (VkImageMemoryBarrier){
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .newLayout = VK_IMAGE_LAYOUT_GENERAL,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = images[i],
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0,
                             VK_REMAINING_ARRAY_LAYERS}};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                       0, NULL, 0, NULL, 3, b);
  for (int i = 0; i < 3; ++i) {
    const VkClearColorValue color = {.float32 = {i == 2 ? 1.0f : 0.0f}};
    vkCmdClearColorImage(cmd, images[i], VK_IMAGE_LAYOUT_GENERAL, &color, 1, &b[i].subresourceRange);
  }
  vkCmdFillBuffer(cmd, s.foam.buffer, 0, VK_WHOLE_SIZE, 0);
  endSingleTimeCommands(ctx->device, ctx->commandPool, ctx->graphicsQueue, cmd);

  const VkDescriptorType sampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  const VkImageLayout general = VK_IMAGE_LAYOUT_GENERAL;
  write_image(ctx, s.set, 2, sampled, s.tiled, s.wave.view, general);
  write_image(ctx, s.set, 3, sampled, s.tiled, s.slope.view, general);
  write_image(ctx, s.set, 4, sampled, s.tiled, s.caustic.view, general);
  write_image(ctx, s.sea_set, 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_NULL_HANDLE, s.wave_store, general);
  write_image(ctx, s.sea_set, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_NULL_HANDLE, s.slope_store, general);
  s.ready = true;
  return true;
}

/* What lies behind is copied here. It grows to the largest window. */
static bool fit(VulkanContext *ctx, VkExtent2D size) {
  if (s.color.image && size.width <= s.size.width && size.height <= s.size.height)
    return true;
  size.width = size.width > s.size.width ? size.width : s.size.width;
  size.height = size.height > s.size.height ? size.height : s.size.height;
  vkDeviceWaitIdle(ctx->device);
  obs_gpu_image_destroy(ctx, &s.color);
  obs_gpu_image_destroy(ctx, &s.depth);
  const VkImageUsageFlags use = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  if (!obs_gpu_target_create(ctx, size, 1, OBS_SCENE_COLOR_FORMAT, use, &s.color) ||
      !obs_gpu_target_create(ctx, size, 1, ctx->primary->depthFormat, use, &s.depth)) {
    obs_gpu_image_destroy(ctx, &s.color);
    return false;
  }
  s.size = size;
  const VkDescriptorType sampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  write_image(ctx, s.set, 0, sampled, s.smooth, s.color.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  write_image(ctx, s.set, 1, sampled, s.exact, s.depth.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  return true;
}

static VkPipeline pipeline(VulkanContext *ctx, const unsigned char *vertex, size_t vertex_size,
                           const unsigned char *fragment, size_t fragment_size,
                           ObsGpuPipelineDesc desc) {
  const VkShaderModule modules[2] = {obs_gpu_shader(ctx, vertex, vertex_size),
                                     obs_gpu_shader(ctx, fragment, fragment_size)};
  VkPipelineShaderStageCreateInfo stages[2];
  for (int i = 0; i < 2; ++i)
    stages[i] = (VkPipelineShaderStageCreateInfo){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT,
        .module = modules[i],
        .pName = "main"};
  desc.stages = stages;
  desc.stage_count = 2;
  desc.layout = s.layout;
  const VkPipeline out = obs_gpu_pipeline_create(ctx, &desc);
  for (int i = 0; i < 2; ++i)
    if (modules[i])
      vkDestroyShaderModule(ctx->device, modules[i], NULL);
  return out;
}
#define CODE(name) name, sizeof(name)

void obs_water_pipeline_create(VulkanContext *ctx) {
  if (!s.layout && !make_layouts(ctx)) {
    fprintf(stderr, "Water is unavailable\n");
    return;
  }
  s.surface = pipeline(ctx, CODE(water_vert_spv), CODE(water_frag_spv),
                       (ObsGpuPipelineDesc){.depth = true, .coarse = true, .name = "Water surface"});
  s.falling = pipeline(ctx, CODE(water_fall_vert_spv), CODE(water_fall_frag_spv),
                       (ObsGpuPipelineDesc){.depth = true, .coarse = true, .name = "Falling water"});
  s.under = pipeline(ctx, post_vert_spv, post_vert_spv_len, CODE(water_under_frag_spv),
                     (ObsGpuPipelineDesc){.name = "Under water"});
  s.shore = pipeline(ctx, post_vert_spv, post_vert_spv_len, CODE(water_shore_frag_spv),
                     (ObsGpuPipelineDesc){.add = true, .name = "Light off water"});
  s.spray = pipeline(ctx, CODE(water_spray_vert_spv), CODE(water_spray_frag_spv),
                     (ObsGpuPipelineDesc){.depth = true, .behind = true, .blend = true,
                                          .name = "Spray"});
  s.box = pipeline(ctx, CODE(water_box_vert_spv), CODE(water_box_frag_spv),
                   (ObsGpuPipelineDesc){.depth = true, .behind = true, .mute = true, .name = "Is it seen"});
  s.caustics = pipeline(ctx, CODE(water_caustic_vert_spv), CODE(water_caustic_frag_spv),
                        (ObsGpuPipelineDesc){.add = true, .color = VK_FORMAT_R16_SFLOAT,
                                             .samples = VK_SAMPLE_COUNT_1_BIT, .name = "Caustics"});
  s.waves = obs_gpu_compute_create(ctx, s.compute, CODE(sea_comp_spv), "Sea");
  obs_fluid_pipeline_create(ctx, s.set_layout);
}

void obs_water_pipeline_destroy(VulkanContext *ctx) {
  obs_fluid_pipeline_destroy(ctx);
  VkPipeline *all[] = {&s.surface, &s.under, &s.caustics, &s.waves, &s.falling, &s.spray, &s.shore, &s.box};
  for (size_t i = 0; i < sizeof(all) / sizeof(*all); ++i) {
    if (*all[i])
      vkDestroyPipeline(ctx->device, *all[i], NULL);
    *all[i] = VK_NULL_HANDLE;
  }
}

void obs_water_shutdown(VulkanContext *ctx) {
  obs_fluid_shutdown(ctx);
  obs_water_pipeline_destroy(ctx);
  ObsGpuImage *images[] = {&s.color, &s.depth, &s.wave, &s.slope, &s.caustic};
  VkImageView *views[] = {&s.wave_store, &s.slope_store};
  for (size_t i = 0; i < 2; ++i)
    if (*views[i])
      vkDestroyImageView(ctx->device, *views[i], NULL);
  for (uint32_t i = 0; i < BODIES; ++i)
    if (s.caustic_layer[i])
      vkDestroyImageView(ctx->device, s.caustic_layer[i], NULL);
  for (size_t i = 0; i < sizeof(images) / sizeof(*images); ++i)
    obs_gpu_image_destroy(ctx, images[i]);
  obs_gpu_buffer_destroy(ctx, &s.work);
  obs_gpu_buffer_destroy(ctx, &s.foam);
  obs_gpu_buffer_destroy(ctx, &s.floor);
  for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
    obs_gpu_buffer_destroy(ctx, &s.seeds[f]);
    obs_gpu_buffer_destroy(ctx, &s.bodies[f]);
    obs_gpu_buffer_destroy(ctx, &s.drops[f]);
    for (uint32_t i = 0; i < OBS_WATER_POOLS; ++i)
      obs_gpu_buffer_destroy(ctx, &s.pools[i].cells[f]);
  }
  const VkSampler samplers[] = {s.smooth, s.exact, s.tiled};
  for (int i = 0; i < 3; ++i)
    if (samplers[i])
      vkDestroySampler(ctx->device, samplers[i], NULL);
  if (s.sight)
    vkDestroyQueryPool(ctx->device, s.sight, NULL);
  if (s.pool_of_sets)
    vkDestroyDescriptorPool(ctx->device, s.pool_of_sets, NULL);
  if (s.layout)
    vkDestroyPipelineLayout(ctx->device, s.layout, NULL);
  if (s.compute)
    vkDestroyPipelineLayout(ctx->device, s.compute, NULL);
  if (s.set_layout)
    vkDestroyDescriptorSetLayout(ctx->device, s.set_layout, NULL);
  if (s.sea_layout)
    vkDestroyDescriptorSetLayout(ctx->device, s.sea_layout, NULL);
  free(s.spectrum);
  free(s.bed);
  memset(&s, 0, sizeof(s));
}

/// Recording

static void memory_barrier(VkCommandBuffer cmd, VkPipelineStageFlags from, VkAccessFlags done,
                           VkPipelineStageFlags to, VkAccessFlags next) {
  vkCmdPipelineBarrier(cmd, from, to, 0, 1,
                       &(VkMemoryBarrier){.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                                          .srcAccessMask = done, .dstAccessMask = next},
                       0, NULL, 0, NULL);
}
#define RUN VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
#define COPY VK_PIPELINE_STAGE_TRANSFER_BIT
#define SHADE (VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)

static void record_waves(VulkanContext *ctx, VkCommandBuffer cmd) {
  const uint32_t f = ctx->currentFrame;
  if (!s.seeded)
    seed();
  if (s.seeds_due & (1u << f) && s.spectrum) {
    memcpy(s.seeds[f].mapped, s.spectrum, (size_t)CASCADES * N * N * sizeof(Seed));
    s.seeds_due &= ~(1u << f);
  }
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.waves);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.compute, 0, 1, &s.sea_set, 0, NULL);
  SeaPush push = {.seeds = s.seeds[f].address, .work = s.work.address, .foam = s.foam.address,
                  .time = s.time, .dt = s.step,
                  .chop = s.has_sea ? (s.sea.choppiness > 0 ? s.sea.choppiness : 1.1f) : 0.0f};
  memory_barrier(cmd, SHADE | COPY, 0, RUN, VK_ACCESS_SHADER_WRITE_BIT);
  for (push.stage = 0; push.stage < 4; ++push.stage) {
    if (push.stage)
      memory_barrier(cmd, RUN, VK_ACCESS_SHADER_WRITE_BIT, RUN,
                     VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    vkCmdPushConstants(cmd, s.compute, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(cmd, N, CASCADES, 1);
  }
  const VkImage images[2] = {s.wave.image, s.slope.image};
  for (uint32_t mip = 1; mip < MIPS; ++mip) {
    memory_barrier(cmd, mip == 1 ? RUN : COPY,
                   mip == 1 ? VK_ACCESS_SHADER_WRITE_BIT : VK_ACCESS_TRANSFER_WRITE_BIT, COPY,
                   VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    const int32_t from = (int32_t)(N >> (mip - 1)), to = (int32_t)(N >> mip);
    const VkImageBlit half = {
        .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 0, CASCADES},
        .srcOffsets = {{0, 0, 0}, {from, from, 1}},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, CASCADES},
        .dstOffsets = {{0, 0, 0}, {to, to, 1}}};
    for (int i = 0; i < 2; ++i)
      vkCmdBlitImage(cmd, images[i], VK_IMAGE_LAYOUT_GENERAL, images[i], VK_IMAGE_LAYOUT_GENERAL,
                     1, &half, VK_FILTER_LINEAR);
  }
  memory_barrier(cmd, COPY, VK_ACCESS_TRANSFER_WRITE_BIT, SHADE, VK_ACCESS_SHADER_READ_BIT);
}

/* The bodies as this frame shows them; which of them are there to be drawn. */
static uint32_t write_bodies(VulkanContext *ctx) {
  const uint32_t f = ctx->currentFrame;
  Body *bodies = s.bodies[f].mapped;
  const float *sun = CTX_LIGHTING(ctx)->sun.direction;
  const float far = fmaxf(sqrtf(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]), 1e-6f);
  uint32_t there = 0;
  for (uint32_t i = 0; i < BODIES; ++i) {
    Pool *p = i < OBS_WATER_POOLS ? &s.pools[i] : NULL;
    if (p ? !p->pool : !s.has_sea)
      continue;
    const ObsWaterLook *look = p ? &p->look : &s.sea.look;
    Body b = {.absorb = {look->absorb[0], look->absorb[1], look->absorb[2], look->foam},
              .scatter = {look->scatter[0], look->scatter[1], look->scatter[2], look->murk},
              .tiles = {TILES[0], TILES[1], TILES[2],
                        p ? look->rain : s.sea.height > 0 ? s.sea.height : 1.0f},
              .sun = {-sun[0] / far, -sun[1] / far, -sun[2] / far, 0}};
    if (p) {
      const ObsPoolDesc *d = obs_pool_desc(p->pool);
      const size_t bytes = (size_t)d->columns * d->rows * 4 * sizeof(float);
      if (!p->cells[f].buffer &&
          !obs_gpu_buffer_create(ctx, MOST_CELLS * 4 * sizeof(float), &p->cells[f]))
        continue;
      memcpy(p->cells[f].mapped, obs_pool_cells(p->pool), bytes);
      memcpy(b.bounds, (float[]){d->min[0], d->min[1], d->max[0], d->max[1]}, sizeof(b.bounds));
      memcpy(b.shape, (float[]){d->level, d->depth, look->roughness, look->ripples}, sizeof(b.shape));
      memcpy(b.grid, (int32_t[]){(int32_t)d->columns, (int32_t)d->rows, (int32_t)i, 0}, sizeof(b.grid));
      memcpy(b.room, p->room, sizeof(b.room));
      memcpy(b.spring, obs_pool_spring_of(p->pool), sizeof(b.spring));
      b.cells = p->cells[f].address;
    } else {
      memcpy(b.shape, (float[]){s.sea.level, 60.0f, look->roughness, 0}, sizeof(b.shape));
      memcpy(b.grid, (int32_t[]){0, 0, (int32_t)i, 1}, sizeof(b.grid));
      if (s.bed) {
        memcpy(b.bed, (float[]){s.bed_origin[0], s.bed_origin[1], s.bed_cell, 1}, sizeof(b.bed));
        b.bed_size[0] = (int32_t)s.bed_nx;
        b.bed_size[1] = (int32_t)s.bed_nz;
        b.floor = s.floor.address;
      }
    }
    bodies[i] = b;
    there |= 1u << i;
  }
  return there;
}

static void set_area(VkCommandBuffer cmd, float x, float y, float width, float height,
                     VkRect2D scissor) {
  vkCmdSetViewport(cmd, 0, 1, &(VkViewport){x, y, width, height, 0, 1});
  vkCmdSetScissor(cmd, 0, 1, &scissor);
}

static void record_caustics(VulkanContext *ctx, VkCommandBuffer cmd, uint32_t there) {
  const VkDescriptorSet sets[3] = {ctx->descriptorSets[ctx->currentFrame][0], s.set,
                                   ctx->lightingSets[ctx->currentFrame]};
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.caustics);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.layout, 0, 3, sets, 0, NULL);
  const VkRect2D area = {{0, 0}, {CAUSTIC, CAUSTIC}};
  set_area(cmd, 0, 0, CAUSTIC, CAUSTIC, area);
  memory_barrier(cmd, SHADE, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
  for (uint32_t i = 0; i < BODIES; ++i) {
    if (!(there >> i & 1))
      continue;
    const WaterPush push = {.body = s.bodies[ctx->currentFrame].address + i * sizeof(Body),
                            .time = s.time};
    const VkRenderingAttachmentInfo to = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                                          .imageView = s.caustic_layer[i],
                                          .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
                                          .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                          .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
    vkCmdBeginRendering(cmd, &(VkRenderingInfo){.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                                                .renderArea = area, .layerCount = 1,
                                                .colorAttachmentCount = 1,
                                                .pColorAttachments = &to});
    vkCmdPushConstants(cmd, s.layout, STAGES, 0, sizeof(push), &push);
    vkCmdDraw(cmd, CAUSTIC_GRID * CAUSTIC_GRID * 6, 1, 0, 0);
    vkCmdEndRendering(cmd);
  }
  memory_barrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, SHADE, VK_ACCESS_SHADER_READ_BIT);
}

/* Copies what has been drawn so far, for the water to look through. */
static void grab(ObsWindow *w, VkCommandBuffer cmd, uint32_t f) {
  const VkImage from[2] = {obs_post_scene_image(w, f), w->depthImage[f]};
  const VkImage to[2] = {s.color.image, s.depth.image};
  const VkImageLayout home[2] = {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
  const VkAccessFlags wrote = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                              VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  const VkPipelineStageFlags drawn = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                     VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
  VkImageMemoryBarrier b[4];
  for (int i = 0; i < 2; ++i) {
    b[i] = (VkImageMemoryBarrier){
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .oldLayout = home[i],
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .srcAccessMask = wrote,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = from[i],
        .subresourceRange = {i ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    b[2 + i] = b[i];
    b[2 + i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b[2 + i].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b[2 + i].srcAccessMask = 0;
    b[2 + i].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b[2 + i].image = to[i];
  }
  vkCmdPipelineBarrier(cmd, drawn | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, COPY, 0, 0, NULL, 0,
                       NULL, 4, b);
  for (int i = 0; i < 2; ++i) {
    const VkImageSubresourceLayers layers = {b[i].subresourceRange.aspectMask, 0, 0, 1};
    vkCmdCopyImage(cmd, from[i], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to[i],
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                   &(VkImageCopy){.srcSubresource = layers, .dstSubresource = layers,
                                  .extent = {w->swapChainExtent.width, w->swapChainExtent.height, 1}});
    b[i].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b[i].newLayout = home[i];
    b[i].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b[i].dstAccessMask = i ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
                           : VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    b[2 + i].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b[2 + i].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b[2 + i].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b[2 + i].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  }
  vkCmdPipelineBarrier(cmd, COPY, drawn | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0,
                       NULL, 4, b);
}

/// What can be seen of it

typedef struct { float low[3], high[3]; } Box;
static bool box_of(int place, Box *b) {
  if (place < FALLING) {
    const Pool *p = &s.pools[place % SHINE];
    if (!p->pool)
      return false;
    const ObsPoolDesc *d = obs_pool_desc(p->pool);
    *b = (Box){{d->min[0] - 0.1f, d->level - 0.6f, d->min[1] - 0.1f}, {d->max[0] + 0.1f, d->level + 0.6f, d->max[1] + 0.1f}};
    if (place >= SHINE) {
      b->high[1] = d->level + REACH;
      for (int a = 0; a < 2; ++a) {
        b->low[2 * a] = fmaxf(d->min[a] - REACH, p->room[a]);
        b->high[2 * a] = fminf(d->max[a] + REACH, p->room[2 + a]);
      }
    }
    return true;
  }
  if (place < TANK) {
    const ObsWaterFall *l = &s.falls[place - FALLING];
    const float drop = fmaxf(l->from[1] - l->floor, 0.0f), t = sqrtf(2.0f * drop / 9.81f), wide = 0.5f * l->width + 0.2f;
    if (!(l->litres > 0) || !(drop > 0))
      return false;
    *b = (Box){{l->from[0] + fminf(l->way[0] * t, 0.0f) - wide, l->floor - 0.1f, l->from[2] + fminf(l->way[1] * t, 0.0f) - wide},
               {l->from[0] + fmaxf(l->way[0] * t, 0.0f) + wide, l->from[1] + 0.1f, l->from[2] + fmaxf(l->way[1] * t, 0.0f) + wide}};
    return true;
  }
  const ObsFluidTank *t = obs_fluid_tank(place - TANK);
  for (int a = 0; t && a < 3; ++a) {
    b->low[a] = t->at[a] - 0.05f;
    b->high[a] = t->at[a] + OBS_FLUID_SIZE[a] + 0.05f;
  }
  return t != NULL;
}

/* `part` becomes the part of the view it can cover: x, y, width, height, 0 to 1. */
static bool on_screen(const Box *b, mat4 vp, float part[4]) {
  int out[5] = {0};
  float low[2] = {1, 1}, high[2] = {-1, -1};
  bool behind = false;
  for (int i = 0; i < 8; ++i) {
    vec4 p = {i & 1 ? b->high[0] : b->low[0], i & 2 ? b->high[1] : b->low[1], i & 4 ? b->high[2] : b->low[2], 1}, c;
    glm_mat4_mulv(vp, p, c);
    out[0] += c[0] > c[3];
    out[1] += c[0] < -c[3];
    out[2] += c[1] > c[3];
    out[3] += c[1] < -c[3];
    out[4] += c[3] < 0;
    behind |= c[3] < 0.05f;
    for (int a = 0; a < 2; ++a) {
      low[a] = fminf(low[a], c[a] / fmaxf(c[3], 0.05f));
      high[a] = fmaxf(high[a], c[a] / fmaxf(c[3], 0.05f));
    }
  }
  for (int i = 0; i < 5; ++i)
    if (out[i] == 8)
      return false;
  for (int a = 0; a < 2; ++a) {
    const float from = behind ? 0.0f : 0.5f + 0.5f * fmaxf(low[a], -1.0f), to = behind ? 1.0f : 0.5f + 0.5f * fminf(high[a], 1.0f);
    part[a] = from;
    part[2 + a] = to - from;
  }
  return true;
}

ObsWaterSight obs_water_sight(void) { return s.count; }

void obs_water_ask(VulkanContext *ctx, VkCommandBuffer cmd) {
  if (!s.sight && vkCreateQueryPool(ctx->device,
                                    &(VkQueryPoolCreateInfo){.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                                                             .queryType = VK_QUERY_TYPE_OCCLUSION,
                                                             .queryCount = MAX_FRAMES_IN_FLIGHT * PLACES},
                                    NULL, &s.sight) != VK_SUCCESS)
    s.sight = VK_NULL_HANDLE;
  if (!s.sight)
    return;
  /* This slot's last frame is done, and so its answers are there. */
  const uint32_t f = ctx->currentFrame, first = f * PLACES;
  s.hidden = 0;
  for (uint32_t i = 0; i < PLACES; ++i) {
    uint32_t samples = 1;
    if (s.asked[f] >> i & 1 && vkGetQueryPoolResults(ctx->device, s.sight, first + i, 1, sizeof(samples), &samples, sizeof(samples), 0) == VK_SUCCESS && !samples)
      s.hidden |= 1u << i;
  }
  s.count = (ObsWaterSight){(uint32_t)__builtin_popcount(s.asked[f]), (uint32_t)__builtin_popcount(s.hidden)};
  s.asked[f] = 0;
  vkCmdResetQueryPool(cmd, s.sight, first, PLACES);
  /* A liquid that stops the moment one looks away would be caught at it. */
  uint32_t still = 0;
  for (int i = 0; i < OBS_FLUID_TANKS; ++i) {
    s.unseen[i] = (s.hidden | s.away[f]) >> (TANK + i) & 1 ? (uint8_t)(s.unseen[i] < PATIENCE ? s.unseen[i] + 1 : PATIENCE) : 0;
    still |= (uint32_t)(s.unseen[i] == PATIENCE) << i;
  }
  s.away[f] = 0;
  obs_fluid_set_hidden(still);
}

void obs_water_watch(VulkanContext *ctx, VkCommandBuffer cmd) {
  if (!s.sight || !s.box || !waterEnabled)
    return;
  const uint32_t f = ctx->currentFrame, views = ctx->renderViewCount ? ctx->renderViewCount : 1;
  bool bound = false;
  for (int i = 0; i < PLACES; ++i) {
    Box b;
    if (!box_of(i, &b))
      continue;
    bool any = false, within = false, near = false;
    for (uint32_t v = 0; v < views; ++v) {
      UniformBufferObject ubo;
      memcpy(&ubo, ctx->uboMapped[f][v], sizeof(ubo));
      float part[4];
      any |= on_screen(&b, ubo.vp, part);
      bool in = true; /* what is around the eye, or cut by the near plane, is seen */
      for (int a = 0; a < 3; ++a)
        in &= ubo.cameraPos[a] > b.low[a] - 0.4f && ubo.cameraPos[a] < b.high[a] + 0.4f;
      within |= in;
      near |= hypotf(ubo.cameraPos[0] - 0.5f * (b.low[0] + b.high[0]), ubo.cameraPos[2] - 0.5f * (b.low[2] + b.high[2])) < 3.0f;
    }
    if (!any && !near)
      s.away[f] |= 1u << i;
    if (!any || within)
      continue;
    if (!bound)
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.box);
    bound = true;
    s.asked[f] |= 1u << i;
    vkCmdBeginQuery(cmd, s.sight, f * PLACES + (uint32_t)i, 0);
    for (uint32_t v = 0; v < views; ++v) {
      const ObsRenderView *at = ctx->renderViewCount ? &ctx->renderViews[v] : NULL;
      if (at) {
        vkCmdSetViewport(cmd, 0, 1, &(VkViewport){at->x, at->y, at->width, at->height, 0, 1});
        vkCmdSetScissor(cmd, 0, 1, &(VkRect2D){{(int32_t)at->x, (int32_t)at->y}, {(uint32_t)ceilf(at->width), (uint32_t)ceilf(at->height)}});
      }
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.layout, 0, 1, &ctx->descriptorSets[f][v], 0, NULL);
      const WaterPush push = {.from = {b.low[0], b.low[1], b.low[2]}, .way = {b.high[0], b.high[1], b.high[2]}};
      vkCmdPushConstants(cmd, s.layout, STAGES, 0, sizeof(push), &push);
      vkCmdDraw(cmd, 36, 1, 0, 0);
    }
    vkCmdEndQuery(cmd, s.sight, f * PLACES + (uint32_t)i);
  }
}

typedef struct { VkCommandBuffer cmd; ObsWindow *w; uint32_t f; bool depth; } Pass;

static void begin(VulkanContext *ctx, const Pass *p) {
  const bool many = ctx->rasterizationSamples != VK_SAMPLE_COUNT_1_BIT;
  const VkImageView scene_view = obs_post_scene_view(p->w, p->f);
  const VkRenderingAttachmentInfo color = {
      .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
      .imageView = many ? p->w->multisampleSceneView[p->f] : scene_view,
      .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .resolveMode = many ? VK_RESOLVE_MODE_AVERAGE_BIT : VK_RESOLVE_MODE_NONE,
      .resolveImageView = many ? scene_view : VK_NULL_HANDLE,
      .resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
  const VkRenderingAttachmentInfo depth = {
      .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
      .imageView = many ? p->w->multisampleDepthView[p->f] : p->w->depthImageView[p->f],
      .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
      .resolveMode = many ? ctx->depthResolveMode : VK_RESOLVE_MODE_NONE,
      .resolveImageView = many ? p->w->depthImageView[p->f] : VK_NULL_HANDLE,
      .resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
      .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
  vkCmdBeginRendering(p->cmd, &(VkRenderingInfo){.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                                                 .pNext = p->depth ? obs_shading_rate_attachment() : NULL,
                                                 .renderArea = {{0, 0}, p->w->swapChainExtent},
                                                 .layerCount = 1,
                                                 .colorAttachmentCount = 1,
                                                 .pColorAttachments = &color,
                                                 .pDepthAttachment = p->depth ? &depth : NULL});
}

/* After the surfaces, whose set and view are still bound. */
static void record_falls(VulkanContext *ctx, VkCommandBuffer cmd, const float box[4],
                         uint32_t seen) {
  if (!s.falling)
    return;
  bool bound = false;
  for (int i = 0; i < OBS_WATER_FALLS; ++i) {
    const ObsWaterFall *l = &s.falls[i];
    if (!(l->litres > 0) || !(l->from[1] > l->floor) || s.hidden >> (FALLING + i) & 1)
      continue;
    if (!bound)
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.falling);
    bound = true;
    const WaterPush push = {
        .body = s.bodies[ctx->currentFrame].address + (uint32_t)__builtin_ctz(seen) * sizeof(Body),
        .time = s.time, .viewport = {box[0], box[1], box[2], box[3]},
        .target = {(float)s.size.width, (float)s.size.height},
        .from = {l->from[0], l->from[1], l->from[2], l->width},
        .way = {l->way[0], l->way[1], l->litres, l->floor}};
    vkCmdPushConstants(cmd, s.layout, STAGES, 0, sizeof(push), &push);
    obs_profile_count_draw(ctx, 1, 24 * 48 * 6, 0);
    vkCmdDraw(cmd, 24 * 48 * 6, 1, 0, 0);
  }
}

/* Drops are blended, so they come last of all that is in the open. */
static void record_spray(VulkanContext *ctx, VkCommandBuffer cmd, const float box[4],
                         uint32_t seen) {
  uint32_t count;
  const ObsDrop *drops = obs_spray_drops(&count);
  ObsGpuBuffer *to = &s.drops[ctx->currentFrame];
  if (!count || !s.spray ||
      (!to->buffer && !obs_gpu_buffer_create(ctx, OBS_SPRAY_MOST * sizeof(*drops), to)))
    return;
  memcpy(to->mapped, drops, count * sizeof(*drops));
  WaterPush push = {
      .body = s.bodies[ctx->currentFrame].address + (uint32_t)__builtin_ctz(seen) * sizeof(Body),
      .time = s.time, .viewport = {box[0], box[1], box[2], box[3]},
      .target = {(float)s.size.width, (float)s.size.height}};
  memcpy(push.spare, &to->address, sizeof(push.spare));
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.spray);
  vkCmdPushConstants(cmd, s.layout, STAGES, 0, sizeof(push), &push);
  obs_profile_count_draw(ctx, count, 6, 0);
  vkCmdDraw(cmd, 6, count, 0, 0);
}

void obs_water_record(VulkanContext *ctx, ObsWindow *w, VkCommandBuffer cmd) {
  bool any = s.has_sea;
  for (uint32_t i = 0; !any && i < OBS_WATER_POOLS; ++i)
    any = s.pools[i].pool != NULL;
  if (!any || !waterEnabled || !s.surface || !s.under || !s.caustics || !s.waves ||
      !prepare(ctx) || !fit(ctx, w->swapChainExtent))
    return;
  const uint32_t f = ctx->currentFrame, views = ctx->renderViewCount ? ctx->renderViewCount : 1;
  const uint32_t there = write_bodies(ctx);
  uint32_t seen = 0, lit = 0;
  float part[OBS_MAX_RENDER_VIEWS][BODIES][4];
  const Body *bodies = s.bodies[f].mapped;
  int inside[OBS_MAX_RENDER_VIEWS];
  bool sunk = false;
  for (uint32_t v = 0; v < views; ++v) {
    UniformBufferObject ubo;
    memcpy(&ubo, ctx->uboMapped[f][v], sizeof(ubo));
    int in = -1;
    /* The near plane reaches a hand's breadth further than the eye. */
    const bool under = obs_water_depth_at(ubo.cameraPos, &in) > -0.15f;
    inside[v] = under ? (in < 0 ? (int)SEA_BODY : in) : -1;
    if (inside[v] >= 0 && !(there >> inside[v] & 1))
      inside[v] = -1;
    sunk |= inside[v] >= 0;
    for (uint32_t i = 0; i < BODIES; ++i)
      if (there >> i & 1) {
        Box b;
        float all[4];
        memcpy(part[v][i], (float[]){0, 0, 1, 1}, sizeof(part[v][i]));
        if (i == SEA_BODY || (!(s.hidden >> i & 1) && box_of((int)i, &b) && on_screen(&b, ubo.vp, all)))
          seen |= 1u << i;
        if (i == SEA_BODY || (!(s.hidden >> (SHINE + i) & 1) && box_of(SHINE + (int)i, &b) && on_screen(&b, ubo.vp, part[v][i])))
          lit |= 1u << i;
      }
    if (inside[v] >= 0)
      seen |= 1u << inside[v];
  }
  bool falls = false;
  for (int i = 0; !falls && i < OBS_WATER_FALLS; ++i) {
    Box b;
    falls = !(s.hidden >> (FALLING + i) & 1) && box_of(FALLING + i, &b);
  }
  const uint32_t guide = seen ? seen : there; /* falls and drops need some body to go by */
  const bool tanks = obs_fluid_visible();
  obs_gpu_stage(ctx, cmd, OBS_GPU_PROFILE_SIMULATION, 0);
  if (tanks) /* they borrow the copy of the scene, and need a body to go by */
    obs_fluid_simulate(ctx, cmd);
  if (seen | lit)
    record_waves(ctx, cmd);
  obs_gpu_stage(ctx, cmd, OBS_GPU_PROFILE_SIMULATION, 1);
  if (!(seen | lit) && !tanks && !falls)
    return;

  obs_gpu_stage(ctx, cmd, OBS_GPU_PROFILE_CAUSTICS, 0);
  if (seen | lit)
    record_caustics(ctx, cmd, seen | lit);
  obs_gpu_stage(ctx, cmd, OBS_GPU_PROFILE_CAUSTICS, 1);
  grab(w, cmd, f);
  enum { BESIDE, SURFACE, INSIDE };
  const VkPipeline with[] = {s.shore, s.surface, s.under};
  for (int pass = s.shore && lit ? BESIDE : SURFACE; pass < INSIDE + (int)sunk; ++pass) {
    if (pass == INSIDE)
      grab(w, cmd, f);
    const Pass to = {cmd, w, f, pass == SURFACE};
    if (pass == BESIDE)
      obs_gpu_stage(ctx, cmd, OBS_GPU_PROFILE_WATER_LIGHT, 0);
    begin(ctx, &to);
    for (uint32_t v = 0; v < views; ++v) {
      if (pass == INSIDE ? inside[v] < 0 : pass == BESIDE && inside[v] >= 0)
        continue;
      const ObsRenderView *at = ctx->renderViewCount ? &ctx->renderViews[v] : NULL;
      const float box[4] = {at ? at->x : 0, at ? at->y : 0,
                            at ? at->width : (float)w->swapChainExtent.width,
                            at ? at->height : (float)w->swapChainExtent.height};
      set_area(cmd, box[0], box[1], box[2], box[3],
               (VkRect2D){{(int32_t)box[0], (int32_t)box[1]},
                          {(uint32_t)ceilf(box[2]), (uint32_t)ceilf(box[3])}});
      const VkDescriptorSet sets[3] = {ctx->descriptorSets[f][v], s.set, ctx->lightingSets[f]};
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, with[pass]);
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.layout, 0, 3, sets, 0, NULL);
      const float *eye = ((const UniformBufferObject *)ctx->uboMapped[f][v])->cameraPos;
      for (uint32_t i = 0; i < BODIES; ++i) {
        if (!((pass == BESIDE ? lit : seen) >> i & 1) || (pass == INSIDE && inside[v] != (int)i))
          continue;
        int in = -1;
        const bool below = inside[v] == (int)i && obs_water_depth_at(eye, &in) > 0;
        const WaterPush push = {.body = s.bodies[f].address + i * sizeof(Body),
                                .below = below, .time = s.time,
                                .viewport = {box[0], box[1], box[2], box[3]},
                                .target = {(float)s.size.width, (float)s.size.height}};
        vkCmdPushConstants(cmd, s.layout, STAGES, 0, sizeof(push), &push);
        /* Its light goes no further than so: the rest of the screen is spared. */
        if (pass == BESIDE) {
          const float *q = part[v][i];
          vkCmdSetScissor(cmd, 0, 1,
                          &(VkRect2D){{(int32_t)(box[0] + q[0] * box[2]), (int32_t)(box[1] + q[1] * box[3])},
                                      {(uint32_t)ceilf(q[2] * box[2]) + 1, (uint32_t)ceilf(q[3] * box[3]) + 1}});
        }
        const uint32_t quads = i == SEA_BODY ? SEA_QUADS
                               : (uint32_t)(bodies[i].grid[0] * bodies[i].grid[1]);
        obs_profile_count_draw(ctx, 1, pass == SURFACE ? quads * 6 : 3, 0);
        vkCmdDraw(cmd, pass == SURFACE ? quads * 6 : 3, 1, 0, 0);
      }
      if (pass == SURFACE) {
        if (tanks)
          obs_fluid_draw(ctx, cmd, sets, box, (float[]){(float)s.size.width, (float)s.size.height});
        if (guide) {
          record_falls(ctx, cmd, box, guide);
          record_spray(ctx, cmd, box, guide);
        }
      }
    }
    vkCmdEndRendering(cmd);
    if (pass == BESIDE)
      obs_gpu_stage(ctx, cmd, OBS_GPU_PROFILE_WATER_LIGHT, 1);
    if (pass == BESIDE)
      memory_barrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
  }
}
