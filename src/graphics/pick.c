/// pick — whose colour a pixel shows
#include "pick.h"
#include "gpu_util.h"
#include "pbr.pick.frag.spv.h"
#include "renderer.h"
#include "scene.h"
#include "sdf.h"
#include "sdf.pick.frag.spv.h"
#include "vulkan_setup.h"
#include <math.h>
#include <string.h>

/* The renderer's own; vulkan_setup.c holds them. */
extern unsigned char pbr_mesh_spv[], pbr_task_spv[], pbr_vert_spv[],
    sdf_vert_spv[];
extern unsigned int pbr_mesh_spv_len, pbr_task_spv_len, pbr_vert_spv_len,
    sdf_vert_spv_len;

/// State

#define REACH 3u /* pixels around the one asked about */
#define SIDE (2u * REACH + 1u)
/* Agrees with OBS_PICK in pbr.frag and sdf.frag: 0 is nothing. */
#define WIRE 0x40000000u
#define BLOB 0x80000000u
#define STAGES                                                                 \
  (VK_SHADER_STAGE_TASK_BIT_EXT | VK_SHADER_STAGE_MESH_BIT_EXT |               \
   VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)

typedef struct {
  uint32_t id;
  float depth;
} Texel;

static struct {
  bool tried, ready;
  VkPipeline meshlets, triangles, wires, blobs;
  ObsGpuImage names, depth;
  ObsGpuBuffer read;
} s;

/// Resources

static VkPipeline pipeline(VulkanContext *ctx, const VkShaderModule *modules,
                           const VkShaderStageFlagBits *stage, uint32_t count,
                           bool lines, const char *name) {
  VkPipelineShaderStageCreateInfo stages[3];
  for (uint32_t i = 0; i < count; ++i)
    stages[i] = (VkPipelineShaderStageCreateInfo){
        .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = stage[i],
        .module = modules[i],
        .pName = "main"};
  return obs_gpu_pipeline_create(
      ctx, &(ObsGpuPipelineDesc){.stages = stages,
                                 .stage_count = count,
                                 .layout = ctx->pipelineLayout,
                                 .depth = true,
                                 .lines = lines,
                                 .color = VK_FORMAT_R32G32_UINT,
                                 .samples = VK_SAMPLE_COUNT_1_BIT,
                                 .name = name});
}

/* Made when first asked for, so nothing of it is paid for at the start. */
static bool prepare(VulkanContext *ctx) {
  if (s.tried)
    return s.ready;
  s.tried = true;
  const VkExtent2D size = {SIDE, SIDE};
  const VkShaderModule modules[] = {
      obs_gpu_shader(ctx, pbr_task_spv, pbr_task_spv_len),
      obs_gpu_shader(ctx, pbr_mesh_spv, pbr_mesh_spv_len),
      obs_gpu_shader(ctx, pbr_pick_frag_spv, sizeof(pbr_pick_frag_spv)),
      obs_gpu_shader(ctx, pbr_vert_spv, pbr_vert_spv_len),
      obs_gpu_shader(ctx, pbr_pick_frag_spv, sizeof(pbr_pick_frag_spv)),
      obs_gpu_shader(ctx, sdf_vert_spv, sdf_vert_spv_len),
      obs_gpu_shader(ctx, sdf_pick_frag_spv, sizeof(sdf_pick_frag_spv))};
  const VkShaderStageFlagBits stages[] = {
      VK_SHADER_STAGE_TASK_BIT_EXT, VK_SHADER_STAGE_MESH_BIT_EXT,
      VK_SHADER_STAGE_FRAGMENT_BIT, VK_SHADER_STAGE_VERTEX_BIT,
      VK_SHADER_STAGE_FRAGMENT_BIT, VK_SHADER_STAGE_VERTEX_BIT,
      VK_SHADER_STAGE_FRAGMENT_BIT};
  s.meshlets = pipeline(ctx, modules, stages, 3, false, "Pick meshlets");
  s.triangles = pipeline(ctx, modules + 3, stages + 3, 2, false, "Pick meshes");
  s.wires = pipeline(ctx, modules + 3, stages + 3, 2, true, "Pick wires");
  s.blobs = pipeline(ctx, modules + 5, stages + 5, 2, false, "Pick blobs");
  for (size_t i = 0; i < sizeof(modules) / sizeof(modules[0]); ++i)
    if (modules[i])
      vkDestroyShaderModule(ctx->device, modules[i], NULL);
  s.ready = s.meshlets && s.triangles && s.wires && s.blobs &&
            obs_gpu_target_create(ctx, size, 1, VK_FORMAT_R32G32_UINT,
                                  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                      VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                  &s.names) &&
            obs_gpu_target_create(ctx, size, 1, ctx->primary->depthFormat,
                                  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                                  &s.depth) &&
            obs_gpu_buffer_create(ctx, SIDE * SIDE * sizeof(Texel), &s.read);
  if (!s.ready)
    fprintf(stderr, "Exact picking is unavailable; bounds will be used\n");
  return s.ready;
}

void obs_pick_shutdown(VulkanContext *ctx) {
  const VkPipeline pipelines[] = {s.meshlets, s.triangles, s.wires, s.blobs};
  for (size_t i = 0; i < sizeof(pipelines) / sizeof(pipelines[0]); ++i)
    if (pipelines[i])
      vkDestroyPipeline(ctx->device, pipelines[i], NULL);
  obs_gpu_image_destroy(ctx, &s.names);
  obs_gpu_image_destroy(ctx, &s.depth);
  obs_gpu_buffer_destroy(ctx, &s.read);
  memset(&s, 0, sizeof(s));
}

/// Drawing

static void push(VulkanContext *ctx, VkCommandBuffer cmd, int mesh) {
  pushConstants.meshIndex = mesh;
  vkCmdPushConstants(cmd, ctx->pipelineLayout, STAGES, 0, sizeof(PushConstants),
                     &pushConstants);
}

static void draw_meshes(VulkanContext *ctx, VkCommandBuffer cmd) {
  VkPipeline bound = VK_NULL_HANDLE;
  vkCmdBindIndexBuffer(cmd, ctx->megaIndexBuffer, 0, VK_INDEX_TYPE_UINT32);
  for (uint32_t i = 0; i < scene->meshes.count; ++i) {
    const Mesh *m = &scene->meshes.items[i];
    const bool still = m->megaBaseVertex != UINT32_MAX;
    if (!m->visible || (!still && m->dynamicBaseVertex == UINT32_MAX))
      continue;
    const bool meshlets = !m->wireframe && still && m->meshletCount &&
                          m->megaBaseMeshlet != UINT32_MAX &&
                          pfnCmdDrawMeshTasksEXT;
    const VkPipeline want = meshlets       ? s.meshlets
                            : m->wireframe ? s.wires
                                           : s.triangles;
    if (want != bound)
      vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, want);
    bound = want;
    push(ctx, cmd, (int)i);
    if (meshlets) {
      pfnCmdDrawMeshTasksEXT(cmd, (m->meshletCount + 31) / 32, 1, 1);
      continue;
    }
    const uint32_t count = m->indexCount ? m->indexCount : m->vertexCount;
    const uint32_t first = m->megaBaseIndex != UINT32_MAX ? m->megaBaseIndex : 0;
    const uint32_t vertex =
        still ? m->megaBaseVertex
              : ctx->megaVertexBufferOffset +
                    ctx->currentFrame * OBS_DYNAMIC_VERTEX_STRIDE(ctx) +
                    m->dynamicBaseVertex;
    vkCmdDrawIndexed(cmd, count, 1, first, (int32_t)vertex, i);
  }
}

static VkImageMemoryBarrier barrier(VkImage image, VkImageAspectFlags aspect,
                                    VkImageLayout from, VkImageLayout to,
                                    VkAccessFlags done, VkAccessFlags next) {
  return (VkImageMemoryBarrier){
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .oldLayout = from,
      .newLayout = to,
      .srcAccessMask = done,
      .dstAccessMask = next,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = image,
      .subresourceRange = {aspect, 0, 1, 0, 1}};
}

static void record(VulkanContext *ctx, VkCommandBuffer cmd, uint32_t x,
                   uint32_t y, uint32_t v) {
  const VkImageMemoryBarrier begin[2] = {
      barrier(s.names.image, VK_IMAGE_ASPECT_COLOR_BIT,
              VK_IMAGE_LAYOUT_UNDEFINED,
              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0,
              VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT),
      barrier(s.depth.image, VK_IMAGE_ASPECT_DEPTH_BIT,
              VK_IMAGE_LAYOUT_UNDEFINED,
              VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, 0,
              VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                  VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT)};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                       VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                           VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                       0, 0, NULL, 0, NULL, 2, begin);
  const VkRenderingAttachmentInfo names = {
      .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
      .imageView = s.names.view,
      .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
  const VkRenderingAttachmentInfo depth = {
      .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
      .imageView = s.depth.view,
      .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
      .clearValue.depthStencil.depth = 1.0f};
  const VkRect2D area = {{0, 0}, {SIDE, SIDE}};
  vkCmdBeginRendering(
      cmd, &(VkRenderingInfo){.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                              .renderArea = area,
                              .layerCount = 1,
                              .colorAttachmentCount = 1,
                              .pColorAttachments = &names,
                              .pDepthAttachment = &depth});
  /* The view as it was, moved so that the pixel falls in the middle. */
  const ObsRenderView *view = ctx->renderViewCount ? &ctx->renderViews[v] : NULL;
  const VkViewport viewport = {
      .x = (view ? view->x : 0.0f) - (float)x + (float)REACH,
      .y = (view ? view->y : 0.0f) - (float)y + (float)REACH,
      .width = view ? view->width : (float)ctx->drawExtent.width,
      .height = view ? view->height : (float)ctx->drawExtent.height,
      .maxDepth = 1.0f};
  vkCmdSetViewport(cmd, 0, 1, &viewport);
  vkCmdSetScissor(cmd, 0, 1, &area);
  const VkDescriptorSet sets[4] = {
      ctx->descriptorSets[ctx->currentFrame][v], ctx->bindlessSet,
      ctx->bindlessSet, ctx->lightingSets[ctx->currentFrame]};
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          ctx->pipelineLayout, 0, 4, sets, 0, NULL);
  renderer_fill_push_addresses(ctx);
  pushConstants.cascadeIndex = -2; /* this camera, whatever hid it before */
  draw_meshes(ctx, cmd);
  if (pushConstants.sdfCount > 0) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s.blobs);
    push(ctx, cmd, -1);
    vkCmdDraw(cmd, 3, 1, 0, 0);
  }
  vkCmdEndRendering(cmd);

  const VkImageMemoryBarrier read =
      barrier(s.names.image, VK_IMAGE_ASPECT_COLOR_BIT,
              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
              VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
              VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                       &read);
  const VkBufferImageCopy copy = {
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .imageExtent = {SIDE, SIDE, 1}};
  vkCmdCopyImageToBuffer(cmd, s.names.image,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.read.buffer, 1,
                         &copy);
  const VkMemoryBarrier host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                                .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                                .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, NULL, 0,
                       NULL);
}

/// Asking

/* On a flat thing depth is even across the picture, so the plane through all
 * of its pixels here is exact. */
static void lean(const Texel *texels, const Texel *found, ObsPick *out) {
  double n = 0, sx = 0, sy = 0, sz = 0, xx = 0, xy = 0, yy = 0, xz = 0, yz = 0;
  for (uint32_t i = 0; i < SIDE * SIDE; ++i) {
    if (texels[i].id != found->id)
      continue;
    const double x = i % SIDE, y = i / SIDE, z = (double)texels[i].depth - (double)found->depth;
    n += 1; sx += x; sy += y; sz += z;
    xx += x * x; xy += x * y; yy += y * y; xz += x * z; yz += y * z;
  }
  if (n < 6)
    return;
  xx -= sx * sx / n; xy -= sx * sy / n; yy -= sy * sy / n;
  xz -= sx * sz / n; yz -= sy * sz / n;
  const double all = xx * yy - xy * xy;
  if (all < 1.0) /* a line of them has no plane */
    return;
  out->slope[0] = (float)((xz * yy - yz * xy) / all);
  out->slope[1] = (float)((yz * xx - xz * xy) / all);
  out->even = true;
}

bool obs_pick_at(VulkanContext *ctx, uint32_t x, uint32_t y, ObsPick *out) {
  *out = (ObsPick){.index = -1, .depth = 1.0f};
  if (!scene || x >= ctx->drawExtent.width || y >= ctx->drawExtent.height)
    return true;
  uint32_t v = 0;
  for (; v < ctx->renderViewCount; ++v) {
    const ObsRenderView *view = &ctx->renderViews[v];
    if ((float)x >= view->x && (float)x < view->x + view->width &&
        (float)y >= view->y && (float)y < view->y + view->height)
      break;
  }
  if (ctx->renderViewCount && v == ctx->renderViewCount)
    return true; /* between the panes */
  vkDeviceWaitIdle(ctx->device);
  if (!prepare(ctx))
    return false;

  /* What is on screen came from the slot before this one. */
  const uint32_t frame = ctx->currentFrame;
  const PushConstants before = pushConstants;
  ctx->currentFrame = (frame + MAX_FRAMES_IN_FLIGHT - 1) % MAX_FRAMES_IN_FLIGHT;
  /* Things may have been made or replaced since. What the card has of those is
   * whatever lay there, and a count read from it can keep it busy forever. It
   * is idle, so its slot can be brought up to date. */
  flushUploadStagingBuffer(ctx);
  flushMeshSSBO(ctx, &scene->meshes);
  if (!obs_sdf_sync_frame(ctx->currentFrame)) {
    ctx->currentFrame = frame;
    return false;
  }
  VkCommandBuffer cmd = beginSingleTimeCommands(ctx->device, ctx->commandPool);
  record(ctx, cmd, x, y, v);
  endSingleTimeCommands(ctx->device, ctx->commandPool, ctx->graphicsQueue, cmd);
  ctx->currentFrame = frame;
  pushConstants = before;

  const Texel *texels = s.read.mapped;
  Texel found = texels[REACH * SIDE + REACH];
  uint32_t nearest = REACH * REACH + 1;
  for (uint32_t i = 0; i < SIDE * SIDE; ++i) {
    const int dx = (int)(i % SIDE) - (int)REACH;
    const int dy = (int)(i / SIDE) - (int)REACH;
    const uint32_t far = (uint32_t)(dx * dx + dy * dy);
    if (!(texels[i].id & BLOB) && (texels[i].id & WIRE) && far < nearest) {
      nearest = far;
      found = texels[i];
    }
  }
  /* Beside a silhouette, not on anything: corners and edges are aimed at. */
  if (!found.id)
    for (uint32_t i = 0; i < SIDE * SIDE; ++i) {
      const int dx = (int)(i % SIDE) - (int)REACH;
      const int dy = (int)(i / SIDE) - (int)REACH;
      const uint32_t far = (uint32_t)(dx * dx + dy * dy);
      if (texels[i].id && far < nearest) {
        nearest = far;
        found = texels[i];
      }
    }
  if (!found.id)
    return true;
  out->kind = found.id & BLOB ? OBS_PICK_SDF : OBS_PICK_MESH;
  out->index = (int)(found.id & ~(BLOB | WIRE)) - 1;
  out->depth = found.depth;
  /* The scene may have lost it since that frame. */
  if (out->index >= (out->kind == OBS_PICK_SDF ? (int)scene->sdf_count
                                               : (int)scene->meshes.count))
    *out = (ObsPick){.index = -1, .depth = 1.0f};
  else
    lean(texels, &found, out);
  return true;
}
