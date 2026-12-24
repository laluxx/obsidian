/// shadow_cascades — scene-fitted, texel-stable directional shadow cascades
#include "shadow_cascades.h"
#include <math.h>

/// Bounds

static void transform_box(mat4 m, const vec3 lo, const vec3 hi, vec3 center,
                          vec3 extent) {
  for (int row = 0; row < 3; ++row) {
    center[row] = m[3][row];
    extent[row] = 0.0f;
    for (int col = 0; col < 3; ++col) {
      center[row] += m[col][row] * (lo[col] + hi[col]) * 0.5f;
      extent[row] += fabsf(m[col][row]) * (hi[col] - lo[col]) * 0.5f;
    }
  }
}

void obs_shadow_bounds_add(ObsShadowBounds *bounds, mat4 model, vec3 local_min,
                           vec3 local_max) {
  vec3 center, extent;
  transform_box(model, local_min, local_max, center, extent);
  for (int i = 0; i < 3; ++i)
    if (!isfinite(center[i]) || !isfinite(extent[i]) || extent[i] < 0.0f)
      return;
  for (int i = 0; i < 3; ++i) {
    const float lo = center[i] - extent[i], hi = center[i] + extent[i];
    bounds->min[i] = bounds->valid ? fminf(bounds->min[i], lo) : lo;
    bounds->max[i] = bounds->valid ? fmaxf(bounds->max[i], hi) : hi;
  }
  bounds->valid = true;
}

bool obs_shadow_cascade_overlaps(mat4 matrix, mat4 model, vec3 local_min,
                                 vec3 local_max) {
  mat4 clip;
  vec3 center, extent;
  glm_mat4_mul(matrix, model, clip);
  transform_box(clip, local_min, local_max, center, extent);
  /* Casters in front of the near plane are depth-clamped, never rejected. */
  return !(fabsf(center[0]) - extent[0] > 1.0f ||
           fabsf(center[1]) - extent[1] > 1.0f || center[2] - extent[2] > 1.0f);
}

/// Fitting

/* Round up on a geometric grid so small camera motion keeps the same extent. */
/* Tiles move in big steps, padded to stay covering, so that a walking camera
 * reuses its cached cascades for many frames instead of redrawing each one. */
#define CASCADE_STEP_TEXELS 256.0f
#define CASCADE_GUARD                                                          \
  (1.0f / (1.0f - CASCADE_STEP_TEXELS / (float)OBS_SHADOW_TILE_SIZE))

static float quantize_up(float value, float steps_per_octave) {
  return exp2f(ceilf(log2f(value) * steps_per_octave - 1e-3f) /
               steps_per_octave);
}

static void box_range(const ObsShadowBounds *box, const vec3 axis, float *lo,
                      float *hi) {
  float center = 0.0f, extent = 0.0f;
  for (int i = 0; i < 3; ++i) {
    center += axis[i] * (box->min[i] + box->max[i]) * 0.5f;
    extent += fabsf(axis[i]) * (box->max[i] - box->min[i]) * 0.5f;
  }
  *lo = center - extent;
  *hi = center + extent;
}

bool obs_shadow_cascades_fit(const ObsShadowFit *fit,
                             ObsShadowCascadeSet *out) {
  if (!fit || !out)
    return false;
  vec3 light;
  glm_vec3_copy((float *)fit->light_direction, light);
  const float light_length = glm_vec3_norm(light);
  if (!isfinite(light_length) || light_length < 1e-6f)
    return false;
  glm_vec3_scale(light, 1.0f / light_length, light);

  /* Rotation-only light basis: translation never perturbs texel snapping. */
  vec3 helper = {0.0f, 1.0f, 0.0f};
  if (fabsf(light[1]) > 0.99f)
    glm_vec3_copy((vec3){0.0f, 0.0f, 1.0f}, helper);
  vec3 right, up;
  glm_vec3_cross(light, helper, right);
  glm_vec3_normalize(right);
  glm_vec3_cross(right, light, up);

  vec3 forward = {-fit->view[0][2], -fit->view[1][2], -fit->view[2][2]};
  vec3 eye;
  for (int i = 0; i < 3; ++i)
    eye[i] = -(fit->view[i][0] * fit->view[3][0] +
               fit->view[i][1] * fit->view[3][1] +
               fit->view[i][2] * fit->view[3][2]);
  const bool orthographic = fit->projection[3][3] == 1.0f;
  const float half_x = 1.0f / fmaxf(fabsf(fit->projection[0][0]), 1e-6f);
  const float half_y = 1.0f / fmaxf(fabsf(fit->projection[1][1]), 1e-6f);
  const float k2 = half_x * half_x + half_y * half_y;

  float near = fmaxf(fit->near_plane, 1e-3f);
  float far = fmaxf(fit->max_distance, near * 2.0f);
  float scene_radius = INFINITY;
  vec3 scene_center = {0};
  if (fit->casters.valid && fit->receivers_bounded) {
    float lo, hi;
    box_range(&fit->casters, forward, &lo, &hi);
    const float eye_depth = glm_vec3_dot(eye, forward);
    far = glm_clamp(quantize_up(fmaxf(hi - eye_depth, near * 2.0f), 2.0f),
                    near * 2.0f, far);
    if (lo - eye_depth > near)
      near = fminf(quantize_up(lo - eye_depth, 2.0f) * 0.7071f, far * 0.5f);
    glm_vec3_center((float *)fit->casters.min, (float *)fit->casters.max,
                    scene_center);
    scene_radius =
        0.5f * glm_vec3_distance((float *)fit->casters.min,
                                 (float *)fit->casters.max);
    /* Keep the scene clear of the shader's cascade fade band. */
    scene_radius = fmaxf(scene_radius * 1.2f, 1e-3f);
  }

  float caster_near = 0.0f, caster_far = 0.0f;
  if (fit->casters.valid)
    box_range(&fit->casters, light, &caster_near, &caster_far);

  out->used = OBS_SHADOW_CASCADES;
  float slice_near = near;
  for (int i = 0; i < OBS_SHADOW_CASCADES; ++i) {
    const float t = (float)(i + 1) / OBS_SHADOW_CASCADES;
    const float logarithmic = near * powf(far / near, t);
    const float uniform = near + (far - near) * t;
    const float slice_far =
        glm_lerp(uniform, logarithmic, glm_clamp(fit->split_lambda, 0, 1));

    /* Minimal sphere around the slice: orientation independent. */
    float center_depth, radius;
    if (orthographic) {
      const float half_depth = (slice_far - slice_near) * 0.5f;
      center_depth = (slice_far + slice_near) * 0.5f;
      radius = sqrtf(k2 + half_depth * half_depth);
    } else {
      center_depth =
          fminf(slice_far, 0.5f * (slice_far + slice_near) * (1.0f + k2));
      const float dz = slice_far - center_depth;
      radius = sqrtf(dz * dz + slice_far * slice_far * k2);
    }
    float snap = 1.0f;
    vec3 center;
    glm_vec3_copy(eye, center);
    glm_vec3_muladds(forward, center_depth, center);
    if (scene_radius <= radius) {
      /* Whole scene fits: camera-independent map, so it stays cached. */
      radius = scene_radius;
      glm_vec3_copy(scene_center, center);
      if (out->used > i + 1)
        out->used = i + 1;
    } else {
      radius = quantize_up(radius, 64.0f) * CASCADE_GUARD;
      snap = CASCADE_STEP_TEXELS;
    }

    const float texel = 2.0f * radius / (float)OBS_SHADOW_TILE_SIZE;
    const float step = snap * texel;
    const float cx = roundf(glm_vec3_dot(center, right) / step) * step;
    const float cy = roundf(glm_vec3_dot(center, up) / step) * step;
    const float cz = roundf(glm_vec3_dot(center, light) / step) * step;
    float z0 = cz - radius * 4.0f, z1 = cz + radius;
    if (fit->casters.valid) {
      /* Skinned casters may leave their rest bounds; keep some headroom. */
      const float margin = (caster_far - caster_near) * 0.1f + texel;
      z0 = fminf(caster_near - margin, cz - radius);
      /* A caster drifting along the light must not move the projection. */
      if (snap > 1.0f)
        z0 = floorf(z0 / (4.0f * step)) * 4.0f * step;
      if (fit->receivers_bounded)
        z1 = fminf(z1, caster_far + margin);
      z1 = fmaxf(z1, z0 + texel);
    }
    const float range = z1 - z0;

    mat4 *m = &out->matrix[i];
    glm_mat4_zero(*m);
    for (int axis = 0; axis < 3; ++axis) {
      (*m)[axis][0] = right[axis] / radius;
      (*m)[axis][1] = up[axis] / radius;
      (*m)[axis][2] = light[axis] / range;
    }
    (*m)[3][0] = -cx / radius;
    (*m)[3][1] = -cy / radius;
    (*m)[3][2] = -z0 / range;
    (*m)[3][3] = 1.0f;
    out->split_far[i] = slice_far;
    out->texel_world[i] = texel;
    out->depth_range[i] = range;
    slice_near = slice_far;
  }
  return true;
}
