/// field_gpu — the SDF world on the GPU: a sparse, nested grid of distances, kept up to date and drawn
#include "field_gpu.h"
#include "camera.h"
#include "field.frag.spv.h"
#include "field.mesh.spv.h"
#include "field_depth.frag.spv.h"
#include "field.task.spv.h"
#include "field_fill.comp.spv.h"
#include "field_probe.comp.spv.h"
#include "field_sort.comp.spv.h"
#include "field_take.comp.spv.h"
#include "field_wire.frag.spv.h"
#include "field_wire.mesh.spv.h"
#include "gpu_util.h"
#include "renderer.h"
#include "vulkan_setup.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/// State

/* Agrees with field_common.glsl. */
enum { LEVELS = 5, SIDE = 48, BLOCK = 4, BLOCKS = SIDE / BLOCK, CAPACITY = 65536, ATLAS_X = 64, ATLAS_Y = 32, ATLAS_Z = 32 };
#define FINEST 0.06f /* metres between two samples nearest to the eye */
#define MOST_BLOCKS (LEVELS * BLOCKS * BLOCKS * BLOCKS)
#define MOST_BRICKS (LEVELS * SIDE * SIDE * SIDE)
#define DRAWS (VK_SHADER_STAGE_TASK_BIT_EXT | VK_SHADER_STAGE_MESH_BIT_EXT | VK_SHADER_STAGE_FRAGMENT_BIT)

typedef struct {
  struct { int32_t low[4]; float voxel[4]; } level[LEVELS];
  VkDeviceAddress edits, nodes, bricks, cells, spare, wants, fills, work;
  int32_t root, wide_count, view, wires;
  uint32_t wide[8], frame;
  float gloss, wet, reach;
} GpuField;
_Static_assert(sizeof(GpuField) == LEVELS * 32 + 128, "agrees with Field in field_common.glsl");
typedef struct { VkDeviceAddress field; int32_t stage, unused; } RunPush;
typedef struct { VkDeviceAddress field, points; } ProbePush;
typedef struct { VkDeviceAddress field, unused; float before[16], eye[4], hzb, tall; } DrawPush;

#define AT_EDITS 4096u
#define AT_NODES (AT_EDITS + OBS_FIELD_SLOTS * sizeof(ObsEdit))
#define AT_WORK (AT_NODES + 2 * OBS_FIELD_SLOTS * sizeof(ObsFieldNode))
#define FRAME_BYTES (AT_WORK + 16 + MOST_BLOCKS * 16)

static struct {
  const ObsField *field, *filled; /* asked for; and the one the bricks are of */
  float eye[3], gloss;
  ObsFieldView3D view, before;
  float reach; /* of the view; what is further away shows the one before */
  bool wires, asked;

  bool ready;
  bool patience_lost;
  int patience; /* frames until memory is asked for again */
  VkDescriptorSetLayout store_layout, look_layout;
  VkPipelineLayout run, look;
  VkDescriptorPool pool;
  VkDescriptorSet store, seen;
  VkSampler smooth;
  VkPipeline sort, take, fill, probe, depth, draw, wire;
  ObsGpuImage atlas[3]; /* distances; colours; roughness, metal, glow */
  ObsGpuBuffer frames[MAX_FRAMES_IN_FLIGHT], bricks, cells, spare, wants, fills, told[MAX_FRAMES_IN_FLIGHT];
  uint64_t sent[MAX_FRAMES_IN_FLIGHT]; /* version of the edits in each */
  int32_t low[LEVELS][3]; /* in blocks */
  bool placed[LEVELS];
  uint64_t cursor;
  bool dirty[LEVELS][BLOCKS][BLOCKS][BLOCKS]; /* by place in the ring */
  uint32_t frame;
  bool counting[MAX_FRAMES_IN_FLIGHT];
  ObsFieldGpuStats stats;
} s = {.reach = 1e9f};

void obs_field_gpu_show(const ObsField *field, const float eye[3]) {
  s.field = field;
  if (field)
    memcpy(s.eye, eye, sizeof(s.eye));
}
void obs_field_gpu_look(ObsFieldView3D view, bool wires) {
  s.view = view < OBS_FIELD_VIEW_COUNT ? view : OBS_FIELD_VIEW_LIT;
  s.wires = wires;
  s.asked = true;
}
void obs_field_gpu_sweep(ObsFieldView3D before, float radius) {
  s.before = before;
  s.reach = radius;
}
const ObsField *obs_field_gpu_shown(void) { return s.field; }
void obs_field_gpu_gloss(float gloss) { s.gloss = fminf(fmaxf(gloss, 0.0f), 1.0f); }
void obs_field_gpu_stats(ObsFieldGpuStats *stats) {
  *stats = s.stats;
  stats->shown = s.field != NULL;
}

/// Resources

static bool make_layouts(VulkanContext *ctx) {
  const VkDescriptorType kinds[2] = {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER};
  const VkShaderStageFlags seen[2] = {VK_SHADER_STAGE_COMPUTE_BIT, VK_SHADER_STAGE_FRAGMENT_BIT};
  VkDescriptorSetLayout *made[2] = {&s.store_layout, &s.look_layout};
  VkDescriptorPoolSize sizes[2];
  for (int i = 0; i < 2; ++i) {
    VkDescriptorSetLayoutBinding b[3];
    for (uint32_t k = 0; k < 3; ++k)
      b[k] = (VkDescriptorSetLayoutBinding){k, kinds[i], 1, seen[i], NULL};
    const VkDescriptorSetLayoutCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 3, .pBindings = b};
    sizes[i] = (VkDescriptorPoolSize){kinds[i], 3};
    if (vkCreateDescriptorSetLayout(ctx->device, &info, NULL, made[i]) != VK_SUCCESS)
      return false;
  }
  const VkDescriptorSetLayout sets[3] = {ctx->descriptorSetLayout, s.look_layout, ctx->lightingSetLayout};
  const VkPushConstantRange ranges[2] = {{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RunPush)}, {DRAWS, 0, sizeof(DrawPush)}};
  const VkPipelineLayoutCreateInfo layouts[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &s.store_layout,
       .pushConstantRangeCount = 1, .pPushConstantRanges = &ranges[0]},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 3, .pSetLayouts = sets,
       .pushConstantRangeCount = 1, .pPushConstantRanges = &ranges[1]}};
  const VkDescriptorPoolCreateInfo pool = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 2, .poolSizeCount = 2, .pPoolSizes = sizes};
  if (vkCreatePipelineLayout(ctx->device, &layouts[0], NULL, &s.run) != VK_SUCCESS ||
      vkCreatePipelineLayout(ctx->device, &layouts[1], NULL, &s.look) != VK_SUCCESS ||
      vkCreateDescriptorPool(ctx->device, &pool, NULL, &s.pool) != VK_SUCCESS)
    return false;
  const VkDescriptorSetLayout both[2] = {s.store_layout, s.look_layout};
  VkDescriptorSet got[2];
  const VkDescriptorSetAllocateInfo want = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                            .descriptorPool = s.pool, .descriptorSetCount = 2, .pSetLayouts = both};
  if (vkAllocateDescriptorSets(ctx->device, &want, got) != VK_SUCCESS)
    return false;
  s.store = got[0];
  s.seen = got[1];
  const VkSamplerAddressMode clamp = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  const VkSamplerCreateInfo sampler = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR,
                                       .minFilter = VK_FILTER_LINEAR, .addressModeU = clamp, .addressModeV = clamp, .addressModeW = clamp};
  return vkCreateSampler(ctx->device, &sampler, NULL, &s.smooth) == VK_SUCCESS;
}

/* Three hundred megabytes, so not before somebody goes there. */
static bool prepare(VulkanContext *ctx) {
  if (s.ready || s.patience-- > 0)
    return s.ready;
  static const VkFormat formats[3] = {VK_FORMAT_R16_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};
  const uint32_t size[3] = {ATLAS_X * 8, ATLAS_Y * 8, ATLAS_Z * 8};
  bool ok = true;
  for (int i = 0; ok && i < 3; ++i)
    ok = obs_gpu_volume_target_create(ctx, size, formats[i], VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, &s.atlas[i]);
  const struct { ObsGpuBuffer *to; VkDeviceSize bytes; } buffers[] = {
      {&s.bricks, CAPACITY * 32}, {&s.cells, MOST_BRICKS * 4}, {&s.spare, 16 + CAPACITY * 4},
      {&s.wants, 16 + MOST_BRICKS * 16}, {&s.fills, 16 + MOST_BRICKS * 16}};
  s.stats.bytes = (uint64_t)size[0] * size[1] * size[2] * 10;
  for (size_t i = 0; ok && i < sizeof(buffers) / sizeof(buffers[0]); ++i) {
    ok = obs_gpu_buffer_create_local(ctx, buffers[i].bytes, buffers[i].to);
    s.stats.bytes += buffers[i].bytes;
  }
  for (int f = 0; ok && f < MAX_FRAMES_IN_FLIGHT; ++f)
    ok = obs_gpu_buffer_create(ctx, FRAME_BYTES, &s.frames[f]) && obs_gpu_buffer_create(ctx, 16, &s.told[f]);
  if (!ok) {
    if (!s.patience_lost)
      fprintf(stderr, "The SDF world waits for memory\n");
    s.patience_lost = true;
    s.patience = 120;
    for (int i = 0; i < 3; ++i)
      obs_gpu_image_destroy(ctx, &s.atlas[i]);
    for (size_t i = 0; i < sizeof(buffers) / sizeof(buffers[0]); ++i)
      obs_gpu_buffer_destroy(ctx, buffers[i].to);
    for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
      obs_gpu_buffer_destroy(ctx, &s.frames[f]);
      obs_gpu_buffer_destroy(ctx, &s.told[f]);
    }
    return false;
  }
  VkCommandBuffer cmd = beginSingleTimeCommands(ctx->device, ctx->commandPool);
  VkImageMemoryBarrier b[3];
  for (int i = 0; i < 3; ++i)
    b[i] = (VkImageMemoryBarrier){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                  .dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                  .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = s.atlas[i].image,
                                  .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0, NULL, 3, b);
  endSingleTimeCommands(ctx->device, ctx->commandPool, ctx->graphicsQueue, cmd);
  VkDescriptorImageInfo images[3];
  VkWriteDescriptorSet writes[6];
  for (uint32_t i = 0; i < 3; ++i) {
    images[i] = (VkDescriptorImageInfo){s.smooth, s.atlas[i].view, VK_IMAGE_LAYOUT_GENERAL};
    for (uint32_t k = 0; k < 2; ++k)
      writes[2 * i + k] = (VkWriteDescriptorSet){
          .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = k ? s.seen : s.store, .dstBinding = i, .descriptorCount = 1,
          .descriptorType = k ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &images[i]};
  }
  vkUpdateDescriptorSets(ctx->device, 6, writes, 0, NULL);
  s.ready = true;
  return true;
}

void obs_field_gpu_pipeline_create(VulkanContext *ctx) {
  if (!s.look && !make_layouts(ctx)) {
    fprintf(stderr, "The SDF world is unavailable\n");
    return;
  }
#define MODULE(name) obs_gpu_shader(ctx, name##_spv, sizeof(name##_spv))
  const VkShaderModule modules[6] = {MODULE(field_task), MODULE(field_mesh), MODULE(field_frag), MODULE(field_depth_frag), MODULE(field_wire_mesh), MODULE(field_wire_frag)};
  static const struct { int mesh, fragment; const char *name; } kinds[3] = {{1, 3, "Field depth"}, {1, 2, "Field"}, {4, 5, "Field wires"}};
  VkPipeline *made[3] = {&s.depth, &s.draw, &s.wire};
#undef MODULE
  for (int k = 0; k < 3; ++k) {
    const int use[3] = {0, kinds[k].mesh, kinds[k].fragment};
    const VkShaderStageFlagBits stage[3] = {VK_SHADER_STAGE_TASK_BIT_EXT, VK_SHADER_STAGE_MESH_BIT_EXT, VK_SHADER_STAGE_FRAGMENT_BIT};
    VkPipelineShaderStageCreateInfo stages[3];
    for (int i = 0; i < 3; ++i)
      stages[i] = (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = stage[i],
                                                    .module = modules[use[i]], .pName = "main"};
    *made[k] = obs_gpu_pipeline_create(
        ctx, &(ObsGpuPipelineDesc){.stages = stages, .stage_count = 3, .layout = s.look, .depth = true, .behind = k == 2, .blend = k == 2, .lines = false,
                                   .mute = k == 0, .again = k == 1, .name = kinds[k].name});
  }
  for (int i = 0; i < 6; ++i)
    if (modules[i])
      vkDestroyShaderModule(ctx->device, modules[i], NULL);
  s.sort = obs_gpu_compute_create(ctx, s.run, field_sort_comp_spv, sizeof(field_sort_comp_spv), "Field sort");
  s.take = obs_gpu_compute_create(ctx, s.run, field_take_comp_spv, sizeof(field_take_comp_spv), "Field take");
  s.fill = obs_gpu_compute_create(ctx, s.run, field_fill_comp_spv, sizeof(field_fill_comp_spv), "Field fill");
  s.probe = obs_gpu_compute_create(ctx, s.run, field_probe_comp_spv, sizeof(field_probe_comp_spv), "Field probe");
  if (!s.draw || !s.sort || !s.take || !s.fill)
    fprintf(stderr, "Field pipelines unavailable; the SDF world will not be drawn\n");
}
void obs_field_gpu_pipeline_destroy(VulkanContext *ctx) {
  VkPipeline *all[] = {&s.sort, &s.take, &s.fill, &s.probe, &s.depth, &s.draw, &s.wire};
  for (int i = 0; i < 7; ++i) {
    if (*all[i])
      vkDestroyPipeline(ctx->device, *all[i], NULL);
    *all[i] = VK_NULL_HANDLE;
  }
}
void obs_field_gpu_shutdown(VulkanContext *ctx) {
  obs_field_gpu_pipeline_destroy(ctx);
  for (int i = 0; i < 3; ++i)
    obs_gpu_image_destroy(ctx, &s.atlas[i]);
  ObsGpuBuffer *all[] = {&s.bricks, &s.cells, &s.spare, &s.wants, &s.fills};
  for (int i = 0; i < 5; ++i)
    obs_gpu_buffer_destroy(ctx, all[i]);
  for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
    obs_gpu_buffer_destroy(ctx, &s.frames[f]);
    obs_gpu_buffer_destroy(ctx, &s.told[f]);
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
  if (s.look_layout)
    vkDestroyDescriptorSetLayout(ctx->device, s.look_layout, NULL);
  memset(&s, 0, sizeof(s));
}

/// What has to be looked at again

static int wrap(int a, int n) { return (a % n + n) % n; }
static float block_size(int level) { return FINEST * (float)(1 << level) * 7.0f * BLOCK; }

static void touch(int level, const int from[3], const int to[3]) {
  int a[3], b[3];
  for (int k = 0; k < 3; ++k) {
    a[k] = from[k] > s.low[level][k] ? from[k] : s.low[level][k];
    b[k] = to[k] < s.low[level][k] + BLOCKS - 1 ? to[k] : s.low[level][k] + BLOCKS - 1;
  }
  for (int z = a[2]; z <= b[2]; ++z)
    for (int y = a[1]; y <= b[1]; ++y)
      for (int x = a[0]; x <= b[0]; ++x)
        s.dirty[level][wrap(z, BLOCKS)][wrap(y, BLOCKS)][wrap(x, BLOCKS)] = true;
}

/* The grids follow the eye block by block; what comes in is new. */
static void follow(void) {
  for (int l = 0; l < LEVELS; ++l) {
    int low[3];
    const float size = block_size(l);
    for (int k = 0; k < 3; ++k) {
      const float at = s.eye[k] / size - 0.5f * BLOCKS;
      low[k] = s.placed[l] ? s.low[l][k] : (int)lroundf(at);
      /* Not at once, or standing on a border would move them to and fro. */
      if (fabsf(at - (float)low[k]) > 0.62f)
        low[k] = (int)lroundf(at);
    }
    int old[3];
    memcpy(old, s.low[l], sizeof(old));
    memcpy(s.low[l], low, sizeof(low));
    if (!s.placed[l]) {
      memset(s.dirty[l], true, sizeof(s.dirty[l]));
      s.placed[l] = true;
      continue;
    }
    for (int k = 0; k < 3; ++k) {
      const int by = low[k] - old[k];
      if (!by)
        continue;
      int a[3], b[3];
      for (int i = 0; i < 3; ++i)
        a[i] = low[i], b[i] = low[i] + BLOCKS - 1;
      if (by > 0)
        a[k] = b[k] - (by < BLOCKS ? by : BLOCKS) + 1;
      else
        b[k] = a[k] + (-by < BLOCKS ? -by : BLOCKS) - 1;
      touch(l, a, b);
    }
  }
}

static void find_changes(void) {
  static ObsFieldBox boxes[512];
  bool everything;
  if (s.filled != s.field) {
    s.filled = s.field;
    s.cursor = 0;
    memset(s.sent, 0xff, sizeof(s.sent));
  }
  const uint32_t n = obs_field_changes(s.field, &s.cursor, boxes, 512, &everything);
  if (everything)
    memset(s.dirty, true, sizeof(s.dirty));
  for (uint32_t i = 0; i < n; ++i)
    for (int l = 0; l < LEVELS; ++l) {
      /* Empty bricks know how far things are, up to two bricks away. */
      const float size = block_size(l), room = 0.55f * size;
      int a[3], b[3];
      for (int k = 0; k < 3; ++k) {
        a[k] = (int)floorf((boxes[i].low[k] - room) / size);
        b[k] = (int)floorf((boxes[i].high[k] + room) / size);
      }
      touch(l, a, b);
    }
}

/// Every frame

static void wait(VkCommandBuffer cmd, VkPipelineStageFlags from, VkPipelineStageFlags to) {
  vkCmdPipelineBarrier(cmd, from, to, 0, 1,
                       &(VkMemoryBarrier){.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                                          .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                                          .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                                                           VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT |
                                                           VK_ACCESS_TRANSFER_WRITE_BIT},
                       0, NULL, 0, NULL);
}

static GpuField *write_field(uint32_t f, const ObsField *field) {
  const VkDeviceAddress at = s.frames[f].address;
  uint8_t *to = s.frames[f].mapped;
  GpuField *g = s.frames[f].mapped;
  ObsFieldView v;
  obs_field_view(field, &v);
  if (s.sent[f] != v.version) {
    s.sent[f] = v.version;
    memcpy(to + AT_EDITS, v.edits, v.slots * sizeof(ObsEdit));
    memcpy(to + AT_NODES, v.nodes, v.node_count * sizeof(ObsFieldNode));
  }
  *g = (GpuField){.edits = at + AT_EDITS, .nodes = at + AT_NODES, .bricks = s.bricks.address, .cells = s.cells.address,
                  .spare = s.spare.address, .wants = s.wants.address, .fills = s.fills.address, .work = at + AT_WORK,
                  .root = v.root, .wide_count = (int32_t)v.wide_count, .view = (int32_t)s.view | (int32_t)s.before << 8, .wires = s.wires, .frame = s.frame, .gloss = s.gloss, .reach = s.reach};
  memcpy(g->wide, v.wide, sizeof(g->wide));
  for (int l = 0; l < LEVELS; ++l) {
    for (int k = 0; k < 3; ++k)
      g->level[l].low[k] = s.low[l][k] * BLOCK;
    g->level[l].voxel[0] = FINEST * (float)(1 << l);
  }
  return g;
}

static uint32_t write_work(uint32_t f) {
  int32_t(*item)[4] = (void *)((uint8_t *)s.frames[f].mapped + AT_WORK + 16);
  uint32_t n = 0;
  for (int l = 0; l < LEVELS; ++l)
    for (int z = 0; z < BLOCKS; ++z)
      for (int y = 0; y < BLOCKS; ++y)
        for (int x = 0; x < BLOCKS; ++x) {
          const int b[3] = {s.low[l][0] + x, s.low[l][1] + y, s.low[l][2] + z};
          bool *dirty = &s.dirty[l][wrap(b[2], BLOCKS)][wrap(b[1], BLOCKS)][wrap(b[0], BLOCKS)];
          if (!*dirty)
            continue;
          *dirty = false;
          memcpy(item[n], b, sizeof(b));
          item[n++][3] = l;
        }
  return n;
}

static bool usable(void) { return s.sort && s.take && s.fill && s.draw; }

/* Everything in here is empty, and every place in the atlas free. */
static void wipe(VkCommandBuffer cmd) {
  static uint32_t numbers[16384];
  vkCmdFillBuffer(cmd, s.cells.buffer, 0, VK_WHOLE_SIZE, 0);
  vkCmdFillBuffer(cmd, s.bricks.buffer, 0, VK_WHOLE_SIZE, 0);
  const uint32_t head[4] = {CAPACITY, 0, 0, 0};
  vkCmdUpdateBuffer(cmd, s.spare.buffer, 0, sizeof(head), head);
  for (uint32_t i = 0; i < CAPACITY; i += 16384) {
    for (uint32_t k = 0; k < 16384; ++k)
      numbers[k] = CAPACITY - 1 - i - k;
    vkCmdUpdateBuffer(cmd, s.spare.buffer, 16 + i * 4, sizeof(numbers), numbers);
  }
}

void obs_field_gpu_update(VulkanContext *ctx, VkCommandBuffer cmd) {
  s.stats.blocks = 0;
  if (!s.field || !usable() || !prepare(ctx))
    return;
  const uint32_t f = ctx->currentFrame;
  const VkPipelineStageFlags compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
  if (s.counting[f]) { /* what this slot saw last time */
    const int32_t *told = s.told[f].mapped;
    s.stats.bricks = (uint32_t)(CAPACITY - told[0]);
    s.stats.lost = (uint32_t)told[1];
    s.stats.room = CAPACITY;
  }
  ++s.frame;
  if (!s.asked) { /* OBSIDIAN_FIELD_VIEW=3 shows from the start what a key would, wires with + 10 */
    const char *view = getenv("OBSIDIAN_FIELD_VIEW");
    const int v = view ? atoi(view) : 0;
    obs_field_gpu_look((ObsFieldView3D)(v % 10), v >= 10);
  }
  if (s.frame == 1)
    wipe(cmd);
  follow();
  find_changes();
  (void)write_field(f, s.field);
  const uint32_t blocks = s.stats.blocks = write_work(f);
  if (!blocks)
    return;
  const uint32_t none[4] = {0, 1, 1, 0};
  wait(cmd, compute | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TASK_SHADER_BIT_EXT | VK_PIPELINE_STAGE_MESH_SHADER_BIT_EXT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | transfer, transfer | compute);
  vkCmdUpdateBuffer(cmd, s.wants.buffer, 0, sizeof(none), none);
  vkCmdUpdateBuffer(cmd, s.fills.buffer, 0, sizeof(none), none);
  wait(cmd, transfer, compute);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.run, 0, 1, &s.store, 0, NULL);
  RunPush push = {.field = s.frames[f].address};
#define PUSH(n) (push.stage = (n), vkCmdPushConstants(cmd, s.run, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push))
  const VkPipelineStageFlags next = compute | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.sort);
  PUSH(0);
  vkCmdDispatch(cmd, blocks, 1, 1);
  wait(cmd, compute, compute);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.take);
  vkCmdDispatch(cmd, 1, 1, 1);
  wait(cmd, compute, next);
  PUSH(1);
  vkCmdDispatchIndirect(cmd, s.wants.buffer, 0);
  wait(cmd, compute, compute);
  PUSH(2);
  vkCmdDispatch(cmd, 1, 1, 1);
  wait(cmd, compute, next);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.fill);
  vkCmdDispatchIndirect(cmd, s.fills.buffer, 0);
#undef PUSH
  wait(cmd, compute, VK_PIPELINE_STAGE_TASK_SHADER_BIT_EXT | VK_PIPELINE_STAGE_MESH_SHADER_BIT_EXT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | transfer);
  vkCmdCopyBuffer(cmd, s.spare.buffer, s.told[f].buffer, 1, &(VkBufferCopy){0, 0, 16});
  s.counting[f] = true;
}

void obs_field_gpu_draw(VulkanContext *ctx, VkCommandBuffer cmd, uint32_t view, bool depth) {
  if (!s.field || !s.ready || !usable() || !s.frame || !pfnCmdDrawMeshTasksEXT)
    return;
  const uint32_t f = ctx->currentFrame;
  const LightingData *light = CTX_LIGHTING(ctx);
  DrawPush push = {.field = s.frames[f].address, .hzb = light->hzbValid && !light->freezeCulling && s.frame > 2 ? 1.0f : 0.0f};
  memcpy(push.before, light->prev_vp, sizeof(push.before));
  for (int k = 0; k < 3; ++k)
    push.eye[k] = camera.position[k];
  push.eye[3] = (float)ctx->rasterizationSamples;
  push.tall = (float)ctx->drawExtent.height;
  const VkDescriptorSet sets[3] = {ctx->descriptorSets[f][view], s.seen, ctx->lightingSets[f]};
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.look, 0, 3, sets, 0, NULL);
  vkCmdPushConstants(cmd, s.look, DRAWS, 0, sizeof(push), &push);
  for (int wires = 0; wires <= (s.wires && s.wire && !depth); ++wires) {
    if (depth && !s.depth)
      return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, depth ? s.depth : wires ? s.wire : s.draw);
    obs_profile_count_mesh_tasks(ctx, CAPACITY / 32, 1, 1);
    pfnCmdDrawMeshTasksEXT(cmd, CAPACITY / 32, 1, 1);
  }
}

/// For tests

bool obs_field_gpu_probe(VulkanContext *ctx, const ObsField *field, float (*points)[4], uint32_t count, float (*answers)[8]) {
  ObsGpuBuffer asked;
  if (!s.probe || !prepare(ctx) || !obs_gpu_buffer_create(ctx, count * 32, &asked))
    return false;
  vkDeviceWaitIdle(ctx->device);
  float(*to)[8] = asked.mapped;
  for (uint32_t i = 0; i < count; ++i)
    memcpy(to[i], points[i], sizeof(points[i]));
  memset(s.sent, 0xff, sizeof(s.sent));
  (void)write_field(0, field);
  VkCommandBuffer cmd = beginSingleTimeCommands(ctx->device, ctx->commandPool);
  const ProbePush push = {s.frames[0].address, asked.address};
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, s.probe);
  vkCmdPushConstants(cmd, s.run, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
  vkCmdDispatch(cmd, count, 1, 1);
  endSingleTimeCommands(ctx->device, ctx->commandPool, ctx->graphicsQueue, cmd);
  memcpy(answers, asked.mapped, count * 32);
  memset(s.sent, 0xff, sizeof(s.sent));
  obs_gpu_buffer_destroy(ctx, &asked);
  return true;
}

bool obs_field_gpu_check(VulkanContext *ctx, ObsFieldGpuFaults *out) {
  *out = (ObsFieldGpuFaults){0};
  ObsGpuBuffer read;
  const VkDeviceSize bricks = CAPACITY * 32, cells = MOST_BRICKS * 4;
  if (!s.ready || !s.field || !obs_gpu_buffer_create(ctx, bricks + cells, &read))
    return false;
  vkDeviceWaitIdle(ctx->device);
  VkCommandBuffer cmd = beginSingleTimeCommands(ctx->device, ctx->commandPool);
  vkCmdCopyBuffer(cmd, s.bricks.buffer, read.buffer, 1, &(VkBufferCopy){0, 0, bricks});
  vkCmdCopyBuffer(cmd, s.cells.buffer, read.buffer, 1, &(VkBufferCopy){0, bricks, cells});
  endSingleTimeCommands(ctx->device, ctx->commandPool, ctx->graphicsQueue, cmd);
  const struct { int32_t at[4]; uint32_t low, high, born, live; } *brick = read.mapped;
  const uint32_t *cell = (const uint32_t *)((const uint8_t *)read.mapped + bricks);
  static uint8_t owners[CAPACITY];
  memset(owners, 0, sizeof(owners));
  for (int l = 0; l < LEVELS; ++l)
    for (int z = 0; z < SIDE; ++z)
      for (int y = 0; y < SIDE; ++y)
        for (int x = 0; x < SIDE; ++x) {
          const int b[3] = {s.low[l][0] * BLOCK + x, s.low[l][1] * BLOCK + y, s.low[l][2] * BLOCK + z};
          const uint32_t c = cell[((l * SIDE + wrap(b[2], SIDE)) * SIDE + wrap(b[1], SIDE)) * SIDE + wrap(b[0], SIDE)];
          ++out->checked;
          if (c >> 31) {
            const uint32_t i = c & 0xffffffu;
            if (i >= CAPACITY || memcmp(brick[i].at, b, sizeof(b)) || brick[i].at[3] != l)
              ++out->foreign;
            else
              ++owners[i];
          } else if ((x * 7 + y * 5 + z * 3 + l) % 11 == 0) { /* some of the empty ones are asked again */
            const float wide = 7.0f * FINEST * (float)(1 << l);
            ObsFieldAt at;
            obs_field_at(s.field, (float[]){((float)b[0] + 0.5f) * wide, ((float)b[1] + 0.5f) * wide, ((float)b[2] + 0.5f) * wide}, wide, &at);
            if (fabsf(at.d) < 0.35f * wide)
              ++out->missing;
          }
        }
  for (int i = 0; i < CAPACITY; ++i) {
    out->astray += (brick[i].live && !owners[i]) || owners[i] > 1;
    out->idle += owners[i] == 1 && !brick[i].live;
  }
  obs_gpu_buffer_destroy(ctx, &read);
  return true;
}
