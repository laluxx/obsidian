/// field_world — the SDF world: its tree, its shapes, its surface for bodies, and the shaders that say the same
#include "context.h"
#include "field.h"
#include "field_gpu.h"
#include "vulkan_setup.h"
#include "window.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_failed;
static void expect(bool ok, const char *what, double got) {
  printf("%s %s (%g)\n", ok ? "ok  " : "FAIL", what, got);
  s_failed += !ok;
}
static uint32_t s_random = 7u;
static float between(float a, float b) {
  s_random = s_random * 1664525u + 1013904223u;
  return a + (b - a) * (float)(s_random >> 8) / 16777216.0f;
}

static ObsEdit any_edit(void) {
  static const float color[3] = {0.6f, 0.3f, 0.2f};
  static const ObsEditKind kinds[5] = {OBS_EDIT_BALL, OBS_EDIT_BOX, OBS_EDIT_CAPSULE, OBS_EDIT_RING, OBS_EDIT_CYLINDER};
  const float at[3] = {between(-30, 30), between(-4, 8), between(-30, 30)};
  const float size[4] = {between(0.3f, 1.6f), between(0.2f, 0.9f), between(0.05f, 0.2f), 0.04f};
  ObsEdit e = obs_edit(kinds[(int)between(0, 4.99f)], (ObsEditOp)between(0, 3.99f), at, size, color, between(0.0f, 0.5f));
  float q[4] = {between(-1, 1), between(-1, 1), between(-1, 1), between(-1, 1)};
  const float n = 1.0f / sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
  for (int i = 0; i < 4; ++i) q[i] *= n;
  obs_edit_place(&e, at, q);
  return e;
}

static void world(ObsField *f) {
  static const float zero[3] = {0}, grey[3] = {0.5f, 0.5f, 0.5f}, white[3] = {0.9f, 0.9f, 0.9f};
  const ObsEdit land = obs_edit(OBS_EDIT_LAND, OBS_EDIT_ADD, zero, (float[]){0.02f, 7.0f, 2.4f, 0}, grey, 0);
  obs_field_set(f, 0, &land);
  ObsEdit crowd = obs_edit(OBS_EDIT_THINGS, OBS_EDIT_MELT, (float[]){10, 0, 5}, (float[]){25, 2.0f, 0.4f, 0.15f}, white, 0.3f);
  crowd.glow[0] = 0.9f;
  obs_field_set(f, 1, &crowd);
}

static void tree(void) {
  ObsField *f = obs_field_open();
  int wrong = 0, missing = 0;
  for (int round = 0; round < 3000; ++round) {
    const uint32_t slot = (uint32_t)between(0, 799.9f);
    const ObsEdit e = any_edit();
    obs_field_set(f, slot, between(0, 1) < 0.35f ? NULL : &e);
    if (round % 50)
      continue;
    const float low[3] = {between(-30, 20), between(-4, 4), between(-30, 20)}, high[3] = {low[0] + 5, low[1] + 3, low[2] + 5};
    uint32_t got[OBS_FIELD_SLOTS], n = obs_field_gather(f, low, high, true, got, OBS_FIELD_SLOTS), k = 0;
    for (uint32_t i = 0; i < OBS_FIELD_SLOTS; ++i) {
      const ObsEdit *o = obs_field_get(f, i);
      float a[3], b[3];
      if (!o || !obs_edit_bounds(o, a, b))
        continue;
      bool in = true;
      for (int c = 0; c < 3; ++c)
        in = in && a[c] <= high[c] && b[c] >= low[c];
      if (!in)
        continue;
      missing += k >= n || got[k] != i;
      ++k;
    }
    wrong += k != n;
  }
  expect(!wrong && !missing, "the tree finds what a search of all finds, in order", wrong + missing);
  const int deep = obs_field_depth(f);
  expect(deep < 26, "and stays shallow", deep);
  for (uint32_t i = 0; i < 2000; ++i) {
    const float at[3] = {(float)i * 0.3f, 0, 0};
    const ObsEdit e = obs_edit(OBS_EDIT_BALL, OBS_EDIT_ADD, at, (float[]){0.5f, 0, 0, 0}, (float[]){1, 1, 1}, 0);
    obs_field_set(f, i, &e);
  }
  expect(obs_field_depth(f) < 40, "even for things in a row", obs_field_depth(f));
  for (uint32_t i = 0; i < OBS_FIELD_SLOTS; ++i)
    obs_field_set(f, i, NULL);
  expect(obs_field_count(f) == 0 && obs_field_depth(f) == 0, "taken out, nothing is left", obs_field_count(f));
  obs_field_close(f);
}

static void shapes(void) {
  ObsField *f = obs_field_open();
  static const float zero[3] = {0}, red[3] = {1, 0, 0}, blue[3] = {0, 0, 1};
  const ObsEdit a = obs_edit(OBS_EDIT_BALL, OBS_EDIT_ADD, zero, (float[]){1, 0, 0, 0}, red, 0);
  const ObsEdit b = obs_edit(OBS_EDIT_BALL, OBS_EDIT_MELT, (float[]){1.9f, 0, 0}, (float[]){1, 0, 0, 0}, blue, 0.6f);
  ObsFieldAt at;
  obs_field_set(f, 0, &a);
  obs_field_at(f, (float[]){2, 0, 0}, 5, &at);
  expect(fabsf(at.d - 1.0f) < 1e-5f, "a ball is as far as it is", at.d);
  obs_field_set(f, 1, &b);
  obs_field_at(f, (float[]){0.95f, 0.45f, 0}, 5, &at);
  expect(at.d < 0 && at.color[0] > 0.2f && at.color[2] > 0.2f, "two that touch become one, and mix", at.d);
  const ObsEdit hole = obs_edit(OBS_EDIT_CAPSULE, OBS_EDIT_CUT, zero, (float[]){0.3f, 3, 0, 0}, blue, 0);
  float t, n[3];
  expect(obs_field_ray(f, (float[]){0, 5, 0}, (float[]){0, -1, 0}, 20, true, &t, n, &at) && fabsf(t - 4) < 0.02f && n[1] > 0.99f, "a ray lands on top", t);
  obs_field_set(f, 2, &hole);
  expect(!obs_field_ray(f, (float[]){0, 5, 0}, (float[]){0, -1, 0}, 20, true, &t, n, &at), "a hole lets it through", 0);
  obs_field_set(f, 2, NULL);
  expect(obs_field_ray(f, (float[]){0, 5, 0}, (float[]){0, -1, 0}, 20, true, &t, n, &at), "until it is taken back", t);
  obs_field_close(f);
}

static void surface(void) {
  ObsField *f = obs_field_open();
  world(f);
  const ObsEdit *land = obs_field_get(f, 0);
  const float from[3] = {0, obs_field_land(land, 0, 0) - 3.2f, 0}, cell = 0.4f;
  uint32_t slots[OBS_FIELD_NEAR];
  const uint32_t n = obs_field_gather(f, (float[]){-1, from[1] - 1, -1}, (float[]){8, from[1] + 8, 8}, true, slots, OBS_FIELD_NEAR);
  const ObsEdit *edits[OBS_FIELD_NEAR];
  for (uint32_t i = 0; i < n; ++i) edits[i] = obs_field_get(f, slots[i]);
  ObsFieldMesh one, two;
  expect(obs_field_mesh(edits, slots, n, from, cell, 16, &one) && one.index_count > 300, "land has a surface to stand on", one.index_count / 3);
  float worst = 0;
  int upside = 0;
  for (uint32_t i = 0; i < one.point_count; ++i) {
    ObsFieldAt at;
    obs_field_eval(edits, slots, n, one.points[i], 0.7f * cell, &at);
    worst = fmaxf(worst, fabsf(at.d));
  }
  for (uint32_t i = 0; i < one.index_count; i += 3) {
    float u[3], v[3], m[3];
    for (int k = 0; k < 3; ++k) {
      u[k] = one.points[one.indices[i + 1]][k] - one.points[one.indices[i]][k];
      v[k] = one.points[one.indices[i + 2]][k] - one.points[one.indices[i]][k];
      m[k] = (one.points[one.indices[i]][k] + one.points[one.indices[i + 1]][k] + one.points[one.indices[i + 2]][k]) / 3;
    }
    const float c[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
    const float l = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    ObsFieldAt out, in;
    for (int k = 0; k < 3; ++k) m[k] += 0.15f * c[k] / fmaxf(l, 1e-9f);
    obs_field_eval(edits, slots, n, m, 0.7f * cell, &out);
    for (int k = 0; k < 3; ++k) m[k] -= 0.30f * c[k] / fmaxf(l, 1e-9f);
    obs_field_eval(edits, slots, n, m, 0.7f * cell, &in);
    upside += in.d > out.d;
  }
  expect(worst < 0.5f * cell, "it lies where the shapes end", worst);
  expect(upside * 50 < (int)one.index_count / 3, "and faces outwards", upside);
  /* The next piece shares the points along the seam. */
  (void)obs_field_mesh(edits, slots, n, (float[]){from[0] + 16 * cell, from[1], from[2]}, cell, 16, &two);
  int seam = 0, lonely = 0;
  for (uint32_t i = 0; i < two.point_count; ++i) {
    if (two.points[i][0] > from[0] + 16 * cell)
      continue;
    ++seam;
    bool met = false;
    for (uint32_t k = 0; !met && k < one.point_count; ++k)
      met = fabsf(one.points[k][0] - two.points[i][0]) + fabsf(one.points[k][1] - two.points[i][1]) + fabsf(one.points[k][2] - two.points[i][2]) < 1e-3f;
    lonely += !met;
  }
  expect(seam > 5 && !lonely, "pieces fit together", lonely);
  free(one.points), free(one.indices), free(two.points), free(two.indices);
  obs_field_close(f);
}

static void same_on_gpu(void) {
  enum { COUNT = 6000 };
  static float points[COUNT][4], answers[COUNT][8];
  ObsField *f = obs_field_open();
  world(f);
  for (uint32_t i = 2; i < 300; ++i) {
    const ObsEdit e = any_edit();
    obs_field_set(f, i, &e);
  }
  const ObsEdit *land = obs_field_get(f, 0);
  for (int i = 0; i < COUNT; ++i) {
    points[i][0] = between(-30, 30);
    points[i][2] = between(-30, 30);
    points[i][1] = obs_field_land(land, points[i][0], points[i][2]) + between(-3, 4);
    points[i][3] = 0.06f;
  }
  if (!obs_field_gpu_probe(&context, f, points, COUNT, answers)) {
    expect(false, "the shaders answer", 0);
    return;
  }
  int far = 0, tinted = 0;
  float worst = 0;
  for (int i = 0; i < COUNT; ++i) {
    uint32_t slots[OBS_FIELD_NEAR];
    const ObsEdit *edits[OBS_FIELD_NEAR];
    float low[3], high[3];
    for (int k = 0; k < 3; ++k) low[k] = points[i][k] - 1, high[k] = points[i][k] + 1;
    const uint32_t n = obs_field_gather(f, low, high, true, slots, OBS_FIELD_NEAR);
    for (uint32_t k = 0; k < n; ++k) edits[k] = obs_field_get(f, slots[k]);
    ObsFieldAt at;
    obs_field_eval(edits, slots, n, points[i], points[i][3], &at);
    const float off = fabsf(at.d - answers[i][3]);
    worst = fmaxf(worst, off);
    far += off > 0.004f;
    for (int k = 0; k < 3; ++k) tinted += fabsf(at.color[k] - answers[i][k]) > 0.02f;
  }
  expect(far < COUNT / 500, "the shaders say what the CPU says", far);
  expect(tinted < COUNT / 100, "in the same colours", tinted);
  printf("     furthest apart: %.4f m\n", (double)worst);
  obs_field_close(f);
}

int main(void) {
  tree();
  shapes();
  surface();
  if (obs_headless_init(160, 90, true)) {
    same_on_gpu();
  } else {
    printf("SKIP the shaders: no GPU\n");
  }
  printf("%s\n", s_failed ? "FAILED" : "PASS: the SDF world");
  return s_failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
