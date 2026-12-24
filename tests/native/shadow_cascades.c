#include "shadow_cascades.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static ObsShadowFit make_fit(vec3 eye, vec3 target) {
  ObsShadowFit fit = {.near_plane = 0.1f,
                      .light_direction = {0.3f, -1.0f, 0.2f},
                      .max_distance = 500.0f,
                      .split_lambda = 0.85f};
  glm_lookat(eye, target, (vec3){0, 1, 0}, fit.view);
  glm_perspective(glm_rad(45.0f), 16.0f / 9.0f, 0.1f, 100.0f, fit.projection);
  fit.projection[1][1] *= -1.0f;
  return fit;
}

static void add_box(ObsShadowFit *fit, vec3 lo, vec3 hi) {
  obs_shadow_bounds_add(&fit->casters, GLM_MAT4_IDENTITY, lo, hi);
}

static void project(mat4 m, vec3 p, vec3 out) {
  vec4 clip;
  glm_mat4_mulv(m, (vec4){p[0], p[1], p[2], 1.0f}, clip);
  glm_vec3_copy(clip, out);
}

/* Every point of a view slice must land inside its cascade tile. */
static void test_slices_are_covered(void) {
  vec3 eye = {12, 7, -3}, target = {0, 1, 4};
  ObsShadowFit fit = make_fit(eye, target);
  add_box(&fit, (vec3){-200, 0, -200}, (vec3){200, 30, 200});
  ObsShadowCascadeSet set;
  assert(obs_shadow_cascades_fit(&fit, &set));
  mat4 inv_view;
  glm_mat4_inv(fit.view, inv_view);
  float near = fit.near_plane;
  for (int c = 0; c < OBS_SHADOW_CASCADES; ++c) {
    assert(set.split_far[c] > near);
    if (c)
      assert(set.texel_world[c] > set.texel_world[c - 1]);
    for (int corner = 0; corner < 8; ++corner) {
      const float z = (corner & 4) ? set.split_far[c] : near;
      vec4 view = {((corner & 1) ? 1 : -1) * z / fit.projection[0][0],
                   ((corner & 2) ? 1 : -1) * z / fit.projection[1][1], -z, 1};
      vec4 world;
      vec3 clip;
      glm_mat4_mulv(inv_view, view, world);
      project(set.matrix[c], world, clip);
      const float slack = 1.0f + 2.0f / OBS_SHADOW_TILE_SIZE;
      assert(fabsf(clip[0]) <= slack && fabsf(clip[1]) <= slack);
    }
    near = set.split_far[c];
  }
  assert(fabsf(set.split_far[3] - 500.0f) < 0.01f);
  assert(set.used == OBS_SHADOW_CASCADES);
}

/* A 10 cm scene must get sub-millimetre texels, not metre-scale ones. */
static void test_small_scene_gets_resolution(void) {
  ObsShadowFit fit = make_fit((vec3){0.4f, 0.3f, 0.4f}, (vec3){0, 0, 0});
  add_box(&fit, (vec3){-0.3f, 0, -0.3f}, (vec3){0.3f, 0.1f, 0.3f});
  fit.receivers_bounded = true;
  ObsShadowCascadeSet set, moved;
  assert(obs_shadow_cascades_fit(&fit, &set));
  assert(set.texel_world[0] < 0.001f);
  /* The last used cascade holds everything; the rest need no rendering. */
  assert(set.used >= 1 && set.used <= OBS_SHADOW_CASCADES);
  assert(!memcmp(set.matrix[set.used - 1], set.matrix[3], sizeof(mat4)));
  for (int corner = 0; corner < 8; ++corner) {
    vec3 clip;
    project(set.matrix[3],
            (vec3){(corner & 1) ? 0.3f : -0.3f, (corner & 2) ? 0.1f : 0.0f,
                   (corner & 4) ? 0.3f : -0.3f},
            clip);
    /* 0.86 = clear of the shader fade band and filter guard. */
    assert(fabsf(clip[0]) < 0.86f && fabsf(clip[1]) < 0.86f);
    assert(clip[2] >= 0.0f && clip[2] <= 1.0f);
  }
  /* Scene-sized cascades ignore the camera, so the cached map stays valid. */
  ObsShadowFit other = make_fit((vec3){-0.5f, 0.35f, 0.3f}, (vec3){0, 0, 0});
  other.casters = fit.casters;
  other.receivers_bounded = true;
  assert(obs_shadow_cascades_fit(&other, &moved));
  assert(!memcmp(set.matrix[3], moved.matrix[3], sizeof(mat4)));
}

/* Camera translation moves a fixed world point by whole texels only. */
static void test_translation_is_texel_stable(void) {
  ObsShadowFit fit = make_fit((vec3){0, 5, 0}, (vec3){0, 4, -10});
  add_box(&fit, (vec3){-400, 0, -400}, (vec3){400, 10, 400});
  ObsShadowCascadeSet a, b;
  assert(obs_shadow_cascades_fit(&fit, &a));
  ObsShadowFit next = make_fit((vec3){0.37f, 5.11f, -0.73f},
                               (vec3){0.37f, 4.11f, -10.73f});
  next.casters = fit.casters;
  assert(obs_shadow_cascades_fit(&next, &b));
  for (int c = 0; c < OBS_SHADOW_CASCADES; ++c) {
    vec3 pa, pb;
    project(a.matrix[c], (vec3){1, 2, -6}, pa);
    project(b.matrix[c], (vec3){1, 2, -6}, pb);
    for (int axis = 0; axis < 2; ++axis) {
      const float texels =
          (pa[axis] - pb[axis]) * 0.5f * (float)OBS_SHADOW_TILE_SIZE;
      assert(fabsf(texels - roundf(texels)) < 0.05f);
    }
  }
}

/* A walking, looking visitor must reuse each tile for many frames. */
static void test_walking_reuses_tiles(void) {
  ObsShadowCascadeSet last = {0};
  int redraws[OBS_SHADOW_CASCADES] = {0};
  for (int frame = 0; frame < 240; ++frame) {
    const float t = (float)frame / 60.0f, yaw = 0.3f * sinf(t);
    vec3 eye = {0.4f * t, 1.7f, -1.6f * t};
    vec3 target = {eye[0] + sinf(yaw), 1.7f, eye[2] - cosf(yaw)};
    ObsShadowFit fit = make_fit(eye, target);
    add_box(&fit, (vec3){-40, -3, -60}, (vec3){40, 5 + 0.002f * frame, 30});
    ObsShadowCascadeSet set;
    assert(obs_shadow_cascades_fit(&fit, &set));
    for (int c = 0; c < OBS_SHADOW_CASCADES; ++c)
      redraws[c] += memcmp(set.matrix[c], last.matrix[c], sizeof(mat4)) != 0;
    last = set;
  }
  printf("tile redraws over 240 walking frames: %d %d %d %d\n", redraws[0],
         redraws[1], redraws[2], redraws[3]);
  assert(redraws[1] < 80 && redraws[2] < 25 && redraws[3] < 12);
}

static void test_edges(void) {
  ObsShadowFit fit = make_fit((vec3){0, 5, 5}, (vec3){0, 0, 0});
  ObsShadowCascadeSet set;
  /* No casters, vertical light and orthographic views stay finite. */
  glm_vec3_copy((vec3){0, -1, 0}, fit.light_direction);
  for (int pass = 0; pass < 2; ++pass) {
    assert(obs_shadow_cascades_fit(&fit, &set));
    for (int c = 0; c < OBS_SHADOW_CASCADES; ++c)
      for (int i = 0; i < 16; ++i)
        assert(isfinite(((float *)set.matrix[c])[i]));
    glm_ortho(-4, 4, -3, 3, 0.1f, 100, fit.projection);
  }
  glm_vec3_zero(fit.light_direction);
  assert(!obs_shadow_cascades_fit(&fit, &set));
  fit.light_direction[0] = NAN;
  assert(!obs_shadow_cascades_fit(&fit, &set));

  ObsShadowBounds bounds = {0};
  obs_shadow_bounds_add(&bounds, GLM_MAT4_IDENTITY, (vec3){NAN, 0, 0},
                        (vec3){1, 1, 1});
  assert(!bounds.valid);
}

static void test_caster_rejection(void) {
  ObsShadowFit fit = make_fit((vec3){0, 5, 5}, (vec3){0, 0, 0});
  add_box(&fit, (vec3){-900, 0, -900}, (vec3){900, 300, 900});
  ObsShadowCascadeSet set;
  assert(obs_shadow_cascades_fit(&fit, &set));
  mat4 far_away, toward_light;
  glm_translate_make(far_away, (vec3){800, 0, 800});
  /* Same light ray as the origin, high above it: must still cast. */
  glm_translate_make(toward_light, (vec3){-75, 250, -50});
  vec3 lo = {-1, -1, -1}, hi = {1, 1, 1};
  assert(obs_shadow_cascade_overlaps(set.matrix[0], GLM_MAT4_IDENTITY, lo, hi));
  assert(obs_shadow_cascade_overlaps(set.matrix[0], toward_light, lo, hi));
  assert(!obs_shadow_cascade_overlaps(set.matrix[0], far_away, lo, hi));
}

int main(void) {
  test_slices_are_covered();
  test_small_scene_gets_resolution();
  test_translation_is_texel_stable();
  test_walking_reuses_tiles();
  test_edges();
  test_caster_rejection();
  puts("ok: shadow cascades cover, fit, stay texel-stable and reject safely");
  return 0;
}
