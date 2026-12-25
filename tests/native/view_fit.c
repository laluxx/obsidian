/// view_fit — things fill what can be seen of a pane, whatever its shape
#include "view_fit.h"

#include <stdio.h>
#include <string.h>

static int s_failed;

static void check(bool ok, const char *what) {
  if (!ok) {
    fprintf(stderr, "FAIL %s\n", what);
    ++s_failed;
  }
}

/* Every point inside the free part, and one side of it reached. */
static void fits(const char *what, vec3 front, float fov, ObsViewRect pane,
                 ObsViewRect seen, vec3 middle, vec3 size) {
  vec3 points[8], at, up = {0, 1, 0}, right, over;
  for (int c = 0; c < 8; ++c)
    for (int i = 0; i < 3; ++i)
      points[c][i] = middle[i] + (c >> i & 1 ? 0.5f : -0.5f) * size[i];
  glm_vec3_normalize(front);
  if (!obs_view_fit(front, up, fov, pane, seen, 0.8f, 0.05f,
                    (vec3 const *)points, 8, at)) {
    check(false, what);
    return;
  }
  glm_vec3_crossn(front, up, right);
  glm_vec3_cross(right, front, over);
  const float pixel = 2.0f * tanf(glm_rad(fov) * 0.5f) / pane.h;
  float low[2] = {INFINITY, INFINITY}, high[2] = {-INFINITY, -INFINITY};
  for (int c = 0; c < 8; ++c) {
    vec3 d;
    glm_vec3_sub(points[c], at, d);
    const float depth = glm_vec3_dot(d, front);
    check(depth > 0.0f, what);
    const float x = pane.x + pane.w * 0.5f +
                    glm_vec3_dot(d, right) / depth / pixel;
    const float y =
        pane.y + pane.h * 0.5f + glm_vec3_dot(d, over) / depth / pixel;
    low[0] = fminf(low[0], x), high[0] = fmaxf(high[0], x);
    low[1] = fminf(low[1], y), high[1] = fmaxf(high[1], y);
  }
  const float w = (high[0] - low[0]) / seen.w, h = (high[1] - low[1]) / seen.h;
  const bool ok =
      fabsf((low[0] + high[0]) * 0.5f - seen.x - seen.w * 0.5f) < 0.02f * seen.w &&
      fabsf((low[1] + high[1]) * 0.5f - seen.y - seen.h * 0.5f) < 0.02f * seen.h &&
      fabsf(fmaxf(w, h) - 0.8f) < 0.01f;
  if (!ok)
    fprintf(stderr, "%s: %.1f..%.1f x %.1f..%.1f, %.3f by %.3f\n", what, low[0],
            high[0], low[1], high[1], w, h);
  check(ok, what);
}

int main(void) {
  const ObsViewRect whole = {0, 0, 1600, 900}, tall = {1200, 24, 400, 876},
                    flat = {0, 24, 1600, 280};
  vec3 ahead = {0, 0, -1}, slanted = {-0.5f, -0.6f, -0.7f};
  fits("whole window", ahead, 60, whole, whole, (vec3){7, 3, -2}, (vec3){2, 4, 1});
  fits("tall split", slanted, 60, tall, tall, (vec3){0, 0, 0}, (vec3){4, 1, 1});
  fits("flat split", slanted, 60, flat, flat, (vec3){9, 0, 0}, (vec3){1, 5, 1});
  fits("beside a panel", slanted, 62, whole, (ObsViewRect){300, 0, 900, 900},
       (vec3){0, 5, 0}, (vec3){3, 3, 3});
  fits("over a panel", ahead, 35, whole, (ObsViewRect){0, 400, 1600, 500},
       (vec3){0, 0, 0}, (vec3){0.1f, 0.1f, 0.02f});
  fits("looking into a corner", slanted, 90, tall,
       (ObsViewRect){1200, 500, 200, 400}, (vec3){0, 0, 0}, (vec3){40, 3, 40});

  ObsViewRect left = obs_view_uncovered(whole, (ObsViewRect){1200, 0, 400, 900});
  check(left.x == 0 && left.w == 1200 && left.h == 900, "right panel");
  left = obs_view_uncovered(left, (ObsViewRect){0, 0, 300, 900});
  check(left.x == 300 && left.w == 900, "both panels");
  left = obs_view_uncovered(whole, (ObsViewRect){400, 0, 800, 300});
  check(left.y == 300 && left.h == 600 && left.w == 1600, "bottom panel");
  left = obs_view_uncovered(flat, (ObsViewRect){0, 400, 800, 300});
  check(!memcmp(&left, &flat, sizeof(left)), "a panel over another pane");
  left = obs_view_uncovered(flat, (ObsViewRect){-10, 0, 2000, 2000});
  check(left.w * left.h == 0.0f, "wholly covered");
  puts(s_failed ? "view_fit: FAIL" : "view_fit: PASS");
  return s_failed != 0;
}
