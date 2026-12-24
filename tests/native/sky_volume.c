/// sky_volume — analytic checks of the interior ambient bake
#include "sky_volume.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static float probe[4], bounce[4];
static const float UP[3] = {0, 1, 0}, DOWN[3] = {0, -1, 0}, SIDE[3] = {1, 0, 0};

static void bake_one(const ObsSkyBox *boxes, size_t n, float x, float y,
                     float z) {
  const ObsSkyGrid grid = {{x, y, z}, 1.0f, {1, 1, 1}};
  const ObsSkyLight light = {{0, -1, 0}, {3, 3, 3}, {1, 1, 1}};
  assert(obs_sky_volume_bake(&grid, boxes, n, &light, probe, bounce));
}

int main(void) {
  /* Nothing in the way: every normal sees the full sky. */
  bake_one(NULL, 0, 0, 0, 0);
  assert(fabsf(obs_sky_visibility(probe, UP) - 1) < 0.02f);
  assert(fabsf(obs_sky_visibility(probe, SIDE) - 1) < 0.02f);

  /* Above a huge sunlit floor: up is open, down is not, sideways is half. */
  const ObsSkyBox floor = {{-1e4f, -1, -1e4f}, {1e4f, 0, 1e4f}, {.5f, .5f, .5f}};
  bake_one(&floor, 1, 0, 1, 0);
  assert(obs_sky_visibility(probe, UP) > 0.97f);
  assert(obs_sky_visibility(probe, DOWN) < 0.03f);
  assert(fabsf(obs_sky_visibility(probe, SIDE) - 0.5f) < 0.03f);
  /* albedo * (sun / pi + sky / 2) */
  assert(fabsf(bounce[0] - 0.5f * (3 / 3.14159265f + 0.5f)) < 0.01f);

  /* Sealed room: no sky, and the sun cannot reach the floor either. */
  const float t = 0.2f;
  const ObsSkyBox room[] = {
      {{-3, -t, -3}, {3, 0, 3}, {1, 0, 0}},  {{-3, 3, -3}, {3, 3 + t, 3}, {1, 0, 0}},
      {{-3 - t, -t, -3 - t}, {-3, 3 + t, 3 + t}, {1, 0, 0}},
      {{3, -t, -3 - t}, {3 + t, 3 + t, 3 + t}, {1, 0, 0}},
      {{-3 - t, -t, -3 - t}, {3 + t, 3 + t, -3}, {1, 0, 0}},
      {{-3 - t, -t, 3}, {3 + t, 3 + t, 3 + t}, {1, 0, 0}}};
  bake_one(room, 6, 0, 1.5f, 0);
  assert(obs_sky_visibility(probe, UP) == 0.0f && probe[0] == 0.0f);
  assert(fabsf(bounce[0] - 0.5f) < 1e-4f && bounce[1] == 0.0f);
  /* Without its roof the same room sees sky upwards only. */
  ObsSkyBox court[5] = {room[0], room[2], room[3], room[4], room[5]};
  bake_one(court, 5, 0, 1.5f, 0);
  assert(obs_sky_visibility(probe, UP) > 0.5f &&
         obs_sky_visibility(probe, DOWN) < 0.2f);
  assert(bounce[0] > 0.5f);

  /* A buried probe carries no weight and separates its sides; repeatable. */
  const ObsSkyBox wall = {{0.9f, -5, -5}, {1.1f, 5, 5}, {1, 1, 1}};
  const ObsSkyGrid line = {{0, 0, 0}, 1.0f, {3, 1, 1}};
  const ObsSkyLight light = {{0, -1, 0}, {1, 1, 1}, {1, 1, 1}};
  float v[12], b[12], v2[12], b2[12];
  assert(obs_sky_volume_bake(&line, &wall, 1, &light, v, b));
  assert(v[4] == 0.0f && b[7] == 0.0f && b[3] == 1.0f && b[11] == 1.0f);
  const ObsSkyBox lid[2] = {wall, {{1.05f, 2, -5}, {9, 3, 5}, {1, 1, 1}}};
  assert(obs_sky_volume_bake(&line, lid, 2, &light, v2, b2));
  assert(!memcmp(v, v2, 4 * sizeof(float)) && v2[8] < v[8] - 0.1f);
  assert(obs_sky_volume_bake(&line, &wall, 1, &light, v2, b2));
  assert(!memcmp(v, v2, sizeof v) && !memcmp(b, b2, sizeof b));

  assert(!obs_sky_volume_bake(&(ObsSkyGrid){.cell = 1}, NULL, 0, &light, v, b));
  puts("ok: sky visibility volume");
  return 0;
}
