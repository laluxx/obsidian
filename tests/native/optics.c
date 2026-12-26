/// optics — rays bend as Snell says, and a prism parts them as it should
#include "optics.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int failures;
#define CHECK(ok, ...) do { if (!(ok)) { fprintf(stderr, "FAIL %d: ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); ++failures; } } while (0)
static const float LOW[2] = {-5, -5}, HIGH[2] = {5, 5};
static const float PI = 3.14159265f;

static float heading(float (*p)[2], int n) { return atan2f(p[n - 1][1] - p[n - 2][1], p[n - 1][0] - p[n - 2][0]); }

int main(void) {
  float p[16][2];
  /* A slab moves a ray aside and leaves its direction alone. */
  const ObsOptic slab = {.corner = {{-0.5f, -3}, {0.5f, -3}, {0.5f, 3}, {-0.5f, 3}}, .count = 4, .index = 1.5f};
  const float tilt = 0.6f;
  int n = obs_optic_trace(&slab, 1, (float[]){-2, -1}, (float[]){cosf(tilt), sinf(tilt)}, 0.55f, LOW, HIGH, p, 16);
  const float inside = atan2f(p[2][1] - p[1][1], p[2][0] - p[1][0]);
  CHECK(n == 4 && fabsf(heading(p, n) - tilt) < 1e-4f, "%d points, leaving at %g", n, (double)heading(p, n));
  CHECK(fabsf(sinf(tilt) - 1.5f * sinf(inside)) < 1e-4f, "it does not bend as Snell says");

  /* The least a prism can turn a ray is known: 2 asin(n sin(A/2)) - A. */
  ObsOptic prism = {.corner = {{-0.5f, -0.2887f}, {0.5f, -0.2887f}, {0, 0.5774f}}, .count = 3, .index = 1.5f, .disperse = 0.012f};
  float least[2] = {10, 10};
  const float waves[2] = {0.45f, 0.65f};
  for (int w = 0; w < 2; ++w)
    for (float a = 0.0f; a < 1.2f; a += 0.002f) {
      const float way[2] = {cosf(a), sinf(a)}, at[2] = {-0.25f - 3 * way[0], 0.1443f - 3 * way[1]};
      n = obs_optic_trace(&prism, 1, at, way, waves[w], LOW, HIGH, p, 16);
      if (n == 4)
        least[w] = fminf(least[w], fabsf(heading(p, n) - a));
    }
  for (int w = 0; w < 2; ++w) {
    const float want = 2 * asinf(obs_optic_index(&prism, waves[w]) * 0.5f) - PI / 3;
    CHECK(fabsf(least[w] - want) < 0.002f, "least deviation %g, not %g", (double)least[w], (double)want);
  }
  CHECK(least[0] > least[1] + 0.02f, "blue does not bend more than red");

  /* Half a square is a perfect mirror from the inside. */
  const ObsOptic half = {.corner = {{0, 0}, {1, 0}, {0, 1}}, .count = 3, .index = 1.5f};
  n = obs_optic_trace(&half, 1, (float[]){-2, 0.4f}, (float[]){1, 0}, 0.55f, LOW, HIGH, p, 16);
  CHECK(n == 5 && fabsf(heading(p, n) + PI / 2) < 1e-3f, "no total reflection: %d points, %g", n, (double)heading(p, n));
  const ObsOptic mirror = {.corner = {{-0.05f, -1}, {0.05f, -1}, {0.05f, 1}, {-0.05f, 1}}, .count = 4, .mirror = true};
  n = obs_optic_trace(&mirror, 1, (float[]){-2, -0.5f}, (float[]){1, 0.3f}, 0.55f, LOW, HIGH, p, 16);
  CHECK(n == 3 && fabsf(heading(p, n) - (PI - atanf(0.3f))) < 1e-3f, "a mirror gives back %g", (double)heading(p, n));
  /* Between two mirrors it must stop asking. */
  ObsOptic two[2] = {mirror, mirror};
  for (int i = 0; i < 4; ++i) two[1].corner[i][0] += 1;
  n = obs_optic_trace(two, 2, (float[]){0.5f, 0}, (float[]){1, 0}, 0.55f, LOW, HIGH, p, 16);
  CHECK(n == 16, "%d points between two mirrors", n);
  if (!failures) puts("optics: PASS");
  return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
