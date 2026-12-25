/// transform_parts — splitting and joining must not move anything
#include "transform_parts.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static void check(vec3 p, vec3 d, vec3 s) {
  mat4 before, after;
  obs_transform_join(p, d, s, before);
  /* An inspector does this every frame something is dragged. */
  glm_mat4_copy(before, after);
  for (int i = 0; i < 200; ++i) {
    vec3 a, b, c;
    obs_transform_split(after, a, b, c);
    obs_transform_join(a, b, c, after);
  }
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j)
      assert(fabsf(before[i][j] - after[i][j]) < 2e-3f);
}

int main(void) {
  for (int x = -170; x <= 170; x += 34)
    for (int y = -90; y <= 90; y += 15)
      for (int z = -170; z <= 170; z += 34) {
        check((vec3){1, -2, 3}, (vec3){x, y, z}, (vec3){1, 1, 1});
        check((vec3){0, 5, 0}, (vec3){x, y, z}, (vec3){0.5f, 2, 3});
        check((vec3){0, 0, 0}, (vec3){x, y, z}, (vec3){-1, 1, 2});
      }
  vec3 p, d, s;
  mat4 m;
  obs_transform_join((vec3){1, 2, 3}, (vec3){20, 30, 40}, (vec3){2, 3, 4}, m);
  obs_transform_split(m, p, d, s);
  assert(fabsf(d[0] - 20) < 1e-2f && fabsf(d[1] - 30) < 1e-2f &&
         fabsf(d[2] - 40) < 1e-2f);
  assert(fabsf(s[0] - 2) < 1e-4f && fabsf(s[1] - 3) < 1e-4f &&
         fabsf(s[2] - 4) < 1e-4f && p[2] == 3);
  /* Flat on one axis is a legal shape. */
  obs_transform_join((vec3){0, 0, 0}, (vec3){0, 0, 0}, (vec3){1, 0, 1}, m);
  obs_transform_split(m, p, d, s);
  assert(s[1] == 0.0f && isfinite(d[0]) && isfinite(d[1]) && isfinite(d[2]));
  puts("transform split and join PASS");
}
