/// view_fit — where a camera has to stand so that things fill part of a pane
#include "view_fit.h"

ObsViewRect obs_view_uncovered(ObsViewRect pane, ObsViewRect cover) {
  const float right = pane.x + pane.w, top = pane.y + pane.h;
  const float left_of = fminf(cover.x, right) - pane.x;
  const float right_of = right - fmaxf(cover.x + cover.w, pane.x);
  const float below = fminf(cover.y, top) - pane.y;
  const float above = top - fmaxf(cover.y + cover.h, pane.y);
  if (cover.w <= 0.0f || cover.h <= 0.0f || left_of >= pane.w ||
      right_of >= pane.w || below >= pane.h || above >= pane.h)
    return pane;
  const ObsViewRect parts[4] = {
      {pane.x, pane.y, left_of, pane.h},
      {right - right_of, pane.y, right_of, pane.h},
      {pane.x, pane.y, pane.w, below},
      {pane.x, top - above, pane.w, above},
  };
  ObsViewRect best = {pane.x, pane.y, 0.0f, 0.0f};
  for (int i = 0; i < 4; ++i)
    if (parts[i].w > 0.0f && parts[i].h > 0.0f &&
        parts[i].w * parts[i].h > best.w * best.h)
      best = parts[i];
  return best;
}

bool obs_view_fit(const vec3 front, const vec3 up, float fov, ObsViewRect pane,
                  ObsViewRect free, float share, float nearest,
                  vec3 const *points, size_t count, vec3 position) {
  if (!count || pane.h <= 0.0f || free.w <= 0.0f || free.h <= 0.0f ||
      !(fov > 0.0f && fov < 180.0f) || !(share > 0.0f))
    return false;
  vec3 axis[3]; /* right, up, ahead */
  glm_vec3_normalize_to((float *)front, axis[2]);
  glm_vec3_cross(axis[2], (float *)up, axis[0]);
  if (glm_vec3_norm(axis[0]) < 1.0e-6f)
    return false;
  glm_vec3_normalize(axis[0]);
  glm_vec3_cross(axis[0], axis[2], axis[1]);

  /* A pixel, one unit ahead. */
  const float pixel = 2.0f * tanf(glm_rad(fov) * 0.5f) / pane.h;
  const float middle[2] = {
      (free.x + free.w * 0.5f - pane.x - pane.w * 0.5f) * pixel,
      (free.y + free.h * 0.5f - pane.y - pane.h * 0.5f) * pixel};
  const float half[2] = {free.w * 0.5f * share * pixel,
                         free.h * 0.5f * share * pixel};

  /* Each side of the free part is a plane through the camera. The points push
   * the two of a pair apart; where those meet is the closest it can stand. */
  float low[2] = {INFINITY, INFINITY}, high[2] = {-INFINITY, -INFINITY};
  float ahead = INFINITY;
  for (size_t p = 0; p < count; ++p) {
    const float depth = glm_vec3_dot((float *)points[p], axis[2]);
    ahead = fminf(ahead, depth);
    for (int i = 0; i < 2; ++i) {
      const float at = glm_vec3_dot((float *)points[p], axis[i]);
      low[i] = fminf(low[i], at - (middle[i] - half[i]) * depth);
      high[i] = fmaxf(high[i], at - (middle[i] + half[i]) * depth);
    }
  }
  float depth = ahead - fmaxf(nearest, 1.0e-4f);
  for (int i = 0; i < 2; ++i)
    depth = fminf(depth, (low[i] - high[i]) / (2.0f * half[i]));
  if (!isfinite(depth))
    return false;
  glm_vec3_scale(axis[2], depth, position);
  for (int i = 0; i < 2; ++i) {
    /* Where there is room to spare, centred as it looks: what is nearer takes
     * up more. The two outermost points decide, and may change on the way. */
    float at = (low[i] + high[i]) * 0.5f + middle[i] * depth;
    for (int turn = 0; turn < 8; ++turn) {
      float least = INFINITY, most = -INFINITY;
      float near[2] = {1.0f, 1.0f}, where[2] = {0.0f, 0.0f};
      for (size_t p = 0; p < count; ++p) {
        const float over =
            1.0f / (glm_vec3_dot((float *)points[p], axis[2]) - depth);
        const float x = glm_vec3_dot((float *)points[p], axis[i]);
        const float seen = (x - at) * over;
        if (seen < least)
          least = seen, near[0] = over, where[0] = x;
        if (seen > most)
          most = seen, near[1] = over, where[1] = x;
      }
      at = (where[0] * near[0] + where[1] * near[1] - 2.0f * middle[i]) /
           (near[0] + near[1]);
    }
    glm_vec3_muladds(axis[i], at, position);
  }
  return true;
}
