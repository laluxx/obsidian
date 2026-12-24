#include "shadow_cache.h"
#include "shadow_cascades.h"
#include <stdlib.h>
#include <string.h>

static uint64_t hash_bytes(uint64_t hash, const void *data, size_t size) {
  const uint8_t *bytes = data;
  for (size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= UINT64_C(1099511628211);
  }
  return hash;
}

#define HASH_FIELD(hash, value) hash_bytes((hash), &(value), sizeof(value))

bool obs_shadow_casts(const Mesh *mesh) {
  return mesh->visible && mesh->meshletCount > 0 && !mesh->wireframe &&
         mesh->megaBaseMeshlet != UINT32_MAX &&
         mesh->megaBaseVertex != UINT32_MAX;
}

bool obs_shadow_deforms(const Mesh *mesh) {
  return mesh->jointOffset >= 0 || mesh->morphCount > 0;
}

/// Motion

bool obs_shadow_motion_update(ObsShadowMotion *motion, const Scene *scene) {
  const size_t count = scene->meshes.count;
  if (count > motion->capacity) {
    const size_t capacity = count + count / 2;
    ObsShadowMotionEntry *items =
        realloc(motion->items, capacity * sizeof(*items));
    if (!items)
      return false;
    motion->items = items;
    motion->capacity = capacity;
  }
  motion->moving = 0;
  for (size_t i = 0; i < count; ++i) {
    const Mesh *mesh = &scene->meshes.items[i];
    ObsShadowMotionEntry *entry = &motion->items[i];
    if (i >= motion->count) {
      /* New meshes start at rest so a loaded scene caches at once. */
      memcpy(entry->model, mesh->model, sizeof(mat4));
      entry->rest = OBS_SHADOW_REST_FRAMES;
    } else if (memcmp(entry->model, mesh->model, sizeof(mat4)) != 0) {
      memcpy(entry->model, mesh->model, sizeof(mat4));
      entry->rest = 0;
    } else if (entry->rest < OBS_SHADOW_REST_FRAMES) {
      ++entry->rest;
    }
    if (obs_shadow_casts(mesh) &&
        (obs_shadow_deforms(mesh) || entry->rest < OBS_SHADOW_REST_FRAMES))
      ++motion->moving;
  }
  motion->count = count;
  return true;
}

bool obs_shadow_motion_is_moving(const ObsShadowMotion *motion,
                                 const Scene *scene, size_t mesh) {
  return obs_shadow_deforms(&scene->meshes.items[mesh]) ||
         (mesh < motion->count &&
          motion->items[mesh].rest < OBS_SHADOW_REST_FRAMES);
}

void obs_shadow_motion_free(ObsShadowMotion *motion) {
  free(motion->items);
  *motion = (ObsShadowMotion){0};
}

/// Plan

static uint64_t hash_caster(const Mesh *mesh, uint64_t mesh_index) {
  uint64_t hash = UINT64_C(14695981039346656037);
  hash = HASH_FIELD(hash, mesh_index);
  hash = hash_bytes(hash, mesh->model, sizeof(mesh->model));
  hash = hash_bytes(hash, mesh->aabbMin, sizeof(mesh->aabbMin));
  hash = hash_bytes(hash, mesh->aabbMax, sizeof(mesh->aabbMax));
  hash = HASH_FIELD(hash, mesh->megaBaseVertex);
  hash = HASH_FIELD(hash, mesh->megaBaseMeshlet);
  hash = HASH_FIELD(hash, mesh->megaBaseMeshletVertex);
  hash = HASH_FIELD(hash, mesh->megaBaseMeshletTriangle);
  hash = HASH_FIELD(hash, mesh->meshletCount);
  hash = HASH_FIELD(hash, mesh->vertexCount);
  hash = HASH_FIELD(hash, mesh->indexCount);
  hash = HASH_FIELD(hash, mesh->textureIndex);
  hash = HASH_FIELD(hash, mesh->materialIndex);
  hash = HASH_FIELD(hash, mesh->alpha_mode);
  hash = HASH_FIELD(hash, mesh->alpha_cutoff);
  hash = HASH_FIELD(hash, mesh->transmissionFactor);
  hash = hash_bytes(hash, mesh->baseColorFactor,
                    sizeof(mesh->baseColorFactor));
  const VkImage texture_image =
      mesh->texture ? mesh->texture->image : VK_NULL_HANDLE;
  const VkImageView texture_view =
      mesh->texture ? mesh->texture->view : VK_NULL_HANDLE;
  hash = HASH_FIELD(hash, texture_image);
  hash = HASH_FIELD(hash, texture_view);
  return hash;
}

bool obs_shadow_cache_plan(const Scene *scene, const LightingData *lighting,
                           const ObsShadowMotion *motion, bool shadows_enabled,
                           uint32_t shadow_draw_count, ObsShadowPlan *out) {
  if (!scene || !lighting || !motion || !out || !shadows_enabled ||
      shadow_draw_count == 0)
    return false;
  *out = (ObsShadowPlan){0};
  uint64_t seed = UINT64_C(14695981039346656037);
  seed = HASH_FIELD(seed, scene->mesh_revision);
  seed = HASH_FIELD(seed, scene->gltf_revision);
  for (int c = 0; c < SHADOW_CASCADE_COUNT; ++c)
    out->key[c] = hash_bytes(seed, lighting->cascadeSpace[c], sizeof(mat4));

  for (size_t i = 0; i < scene->meshes.count; ++i) {
    Mesh *mesh = &scene->meshes.items[i];
    if (!obs_shadow_casts(mesh))
      continue;
    const bool moving = obs_shadow_motion_is_moving(motion, scene, i);
    uint64_t caster = 0;
    for (int c = 0; c < SHADOW_CASCADE_COUNT; ++c) {
      /* Deforming meshes may leave their rest bounds: never reject them. */
      if (!obs_shadow_deforms(mesh) &&
          !obs_shadow_cascade_overlaps(((LightingData *)lighting)->cascadeSpace[c],
                                       mesh->model, mesh->aabbMin,
                                       mesh->aabbMax))
        continue;
      if (moving) {
        out->moving |= 1u << c;
        continue;
      }
      if (!caster)
        caster = hash_caster(mesh, i);
      out->key[c] = HASH_FIELD(out->key[c], caster);
    }
  }
  return true;
}

#undef HASH_FIELD
