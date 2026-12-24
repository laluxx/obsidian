#pragma once
/// shadow_cascades — scene-fitted, texel-stable directional shadow cascades
/// Pure math: no Vulkan handles, no global state.

#include <cglm/cglm.h>
#include <stdbool.h>
#include <stdint.h>

#define OBS_SHADOW_CASCADES 4
/* Shadow atlas is a 2x2 grid of square cascade tiles. */
#define OBS_SHADOW_TILE_SIZE 2048u
#define OBS_SHADOW_ATLAS_SIZE (OBS_SHADOW_TILE_SIZE * 2u)

typedef enum {
  OBS_SHADOW_QUALITY_PCF = 0,  /* fixed-width filter */
  OBS_SHADOW_QUALITY_PCSS = 1, /* contact-hardening penumbrae */
} ObsShadowQuality;

typedef struct {
  int quality;           /* ObsShadowQuality */
  float sun_angle_deg;   /* apparent light diameter; drives penumbra width */
  float max_distance;    /* world units covered from the camera */
  float split_lambda;    /* 0 = uniform splits, 1 = logarithmic */
  float strength;        /* 0 = no darkening, 1 = full shadow */
} ObsShadowSettings;

/* Production defaults, shared by the windowed and headless renderers. */
#define OBS_SHADOW_SETTINGS_DEFAULT                                            \
  ((ObsShadowSettings){.quality = OBS_SHADOW_QUALITY_PCSS,                     \
                       .sun_angle_deg = 1.5f,                                  \
                       .max_distance = 500.0f,                                 \
                       .split_lambda = 0.85f,                                  \
                       .strength = 1.0f})

typedef struct {
  vec3 min, max;
  bool valid;
} ObsShadowBounds;

typedef struct {
  mat4 view;
  mat4 projection; /* perspective or orthographic; Y may be flipped */
  float near_plane;
  vec3 light_direction; /* direction light travels; need not be normalized */
  float max_distance;
  float split_lambda;
  ObsShadowBounds casters;
  /* Every shadow receiver lies inside `casters`: coverage may shrink to it. */
  bool receivers_bounded;
} ObsShadowFit;

typedef struct {
  mat4 matrix[OBS_SHADOW_CASCADES]; /* world -> clip, z in [0,1] */
  /* Later cascades are never sampled: an earlier one holds the whole scene. */
  int used;
  float split_far[OBS_SHADOW_CASCADES];
  float texel_world[OBS_SHADOW_CASCADES]; /* world size of one shadow texel */
  float depth_range[OBS_SHADOW_CASCADES]; /* world length of z in [0,1] */
} ObsShadowCascadeSet;

void obs_shadow_bounds_add(ObsShadowBounds *bounds, mat4 model, vec3 local_min,
                           vec3 local_max);
bool obs_shadow_cascades_fit(const ObsShadowFit *fit, ObsShadowCascadeSet *out);
/* Conservative: false only if the box cannot cast into the cascade tile. */
bool obs_shadow_cascade_overlaps(mat4 matrix, mat4 model, vec3 local_min,
                                 vec3 local_max);
