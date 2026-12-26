/// handles — what pulling at a handle means: rays, axes, planes and steps, and nothing else
#include "handles.h"

float obs_handle_step(float value, float step) { return step > 0.0f ? roundf(value / step) * step : value; }

bool obs_handle_along(const vec3 from, const vec3 axis, const vec3 eye, const vec3 way, float *along) {
  vec3 off = {from[0] - eye[0], from[1] - eye[1], from[2] - eye[2]};
  const float aa = glm_vec3_dot((float *)axis, (float *)axis), b = glm_vec3_dot((float *)axis, (float *)way);
  const float apart = aa - b * b;
  if (!(apart > 1e-3f * aa))
    return false;
  *along = (b * glm_vec3_dot((float *)way, off) - glm_vec3_dot((float *)axis, off)) / apart;
  return isfinite(*along);
}

bool obs_handle_plane(const vec3 from, const vec3 normal, const vec3 eye, const vec3 way, float most, vec3 at) {
  const float toward = glm_vec3_dot((float *)way, (float *)normal);
  if (fabsf(toward) < 1e-5f)
    return false;
  const float t = ((from[0] - eye[0]) * normal[0] + (from[1] - eye[1]) * normal[1] + (from[2] - eye[2]) * normal[2]) / toward;
  if (!(t > 0.0f && t < most))
    return false;
  for (int k = 0; k < 3; ++k)
    at[k] = eye[k] + t * way[k];
  return true;
}

float obs_handle_angle(const vec3 from, const vec3 to, const vec3 normal) {
  vec3 across;
  glm_vec3_cross((float *)from, (float *)to, across);
  return atan2f(glm_vec3_dot(across, (float *)normal), glm_vec3_dot((float *)from, (float *)to));
}
float obs_handle_unwind(float angle, float last) { return angle + 2.0f * GLM_PIf * roundf((last - angle) / (2.0f * GLM_PIf)); }

static void around(const vec3 pivot, mat4 m) {
  mat4 there, back;
  glm_translate_make(there, (float *)pivot);
  glm_translate_make(back, (vec3){-pivot[0], -pivot[1], -pivot[2]});
  glm_mat4_mul(m, back, m);
  glm_mat4_mul(there, m, m);
}
void obs_handle_turn(const vec3 pivot, const vec3 axis, float angle, mat4 out) {
  glm_rotate_make(out, angle, (float *)axis);
  around(pivot, out);
}
void obs_handle_stretch(const vec3 pivot, mat3 axes, const vec3 by, mat4 out) {
  glm_mat4_identity(out);
  for (int c = 0; c < 3; ++c)
    for (int r = 0; r < 3; ++r)
      out[c][r] = by[0] * axes[0][r] * axes[0][c] + by[1] * axes[1][r] * axes[1][c] + by[2] * axes[2][r] * axes[2][c];
  around(pivot, out);
}

float obs_handle_segment(const vec2 p, const vec2 a, const vec2 b) {
  const float x = b[0] - a[0], y = b[1] - a[1], long2 = x * x + y * y;
  const float t = long2 > 1e-6f ? glm_clamp(((p[0] - a[0]) * x + (p[1] - a[1]) * y) / long2, 0.0f, 1.0f) : 0.0f;
  return hypotf(a[0] + t * x - p[0], a[1] + t * y - p[1]);
}
bool obs_handle_inside(const vec2 p, const vec2 *corners, int count) {
  int left = 0, right = 0;
  for (int i = 0; i < count; ++i) {
    const float *a = corners[i], *b = corners[(i + 1) % count];
    const float side = (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]);
    left += side > 0.0f;
    right += side < 0.0f;
  }
  return !left || !right;
}
