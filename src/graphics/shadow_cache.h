#pragma once
/// shadow_cache — decides which cascade tiles need redrawing
/// Resting casters live in a cached layer; moving and deforming casters are
/// drawn over a copy of it, so motion never re-renders the whole scene.

#include "renderer.h"
#include "scene.h"
#include <stdbool.h>
#include <stdint.h>

/* Frames a mesh must rest before it joins the cached layer. */
#define OBS_SHADOW_REST_FRAMES 30u

typedef struct {
  mat4 model;
  uint32_t rest; /* frames since the transform last changed, saturating */
} ObsShadowMotionEntry;

typedef struct {
  ObsShadowMotionEntry *items;
  size_t count, capacity;
  uint32_t moving; /* casters currently drawn dynamically */
} ObsShadowMotion;

typedef struct {
  uint64_t key[SHADOW_CASCADE_COUNT]; /* resting casters and projection */
  uint32_t moving;                    /* cascades overlapped by movers */
} ObsShadowPlan;

bool obs_shadow_casts(const Mesh *mesh);
bool obs_shadow_deforms(const Mesh *mesh);

/* Call once per frame, before planning. False on allocation failure. */
bool obs_shadow_motion_update(ObsShadowMotion *motion, const Scene *scene);
bool obs_shadow_motion_is_moving(const ObsShadowMotion *motion,
                                 const Scene *scene, size_t mesh);
void obs_shadow_motion_free(ObsShadowMotion *motion);

/* False when there is nothing to draw or cache. */
bool obs_shadow_cache_plan(const Scene *scene, const LightingData *lighting,
                           const ObsShadowMotion *motion, bool shadows_enabled,
                           uint32_t shadow_draw_count, ObsShadowPlan *out);
