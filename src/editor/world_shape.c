/// world_shape — the shapes everything melts into, as things the editor can point at, add and stretch
#include "world_shape.h"
#include "camera.h"
#include "editor.h"
#include "field_gpu.h"
#include "editor_internal.h"
#include "scene.h"
#include "sdf_world.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/// Asking

int obs_world_shape_under(const float from[3], const float way[3], float most, float *distance) {
  const ObsField *field = obs_field_gpu_shown();
  float t = most, normal[3];
  ObsFieldAt at;
  *distance = most;
  if (!field || !scene || !obs_field_ray(field, from, way, most, true, &t, normal, &at))
    return -1;
  *distance = t;
  const float p[3] = {from[0] + t * way[0], from[1] + t * way[1], from[2] + t * way[2]};
  uint32_t slots[OBS_FIELD_NEAR];
  const uint32_t n = obs_field_gather(field, (float[]){p[0] - 0.5f, p[1] - 0.5f, p[2] - 0.5f},
                                      (float[]){p[0] + 0.5f, p[1] + 0.5f, p[2] + 0.5f}, true, slots, OBS_FIELD_NEAR);
  int wall = -1, nearest = -1;
  float best = INFINITY;
  for (uint32_t i = 0; i < n; ++i) {
    if (slots[i] >= scene->sdf_count || !scene->sdfs[slots[i]].world)
      continue;
    ObsEdit alone = *obs_field_get(field, slots[i]);
    const uint32_t op = alone.op & 255u;
    alone.op = (alone.op & ~255u) | OBS_EDIT_ADD;
    const ObsEdit *edits[1] = {&alone};
    ObsFieldAt own;
    obs_field_eval(edits, &slots[i], 1, p, 0.01f, &own);
    if (op == OBS_EDIT_CUT && fabsf(own.d) < 0.08f)
      wall = (int)slots[i]; /* the last one cut it */
    if (op != OBS_EDIT_CUT && op != OBS_EDIT_STAIN && fabsf(own.d) < best) {
      best = fabsf(own.d);
      nearest = (int)slots[i];
    }
  }
  if (wall >= 0)
    return wall;
  if (at.slot >= 0 && (uint32_t)at.slot < scene->sdf_count && scene->sdfs[at.slot].world)
    return at.slot;
  return nearest;
}

/// Size

/* The one of two or three factors that was pulled. */
static float pulled(float a, float b, float c) {
  const float x = fabsf(a - 1.0f) > fabsf(b - 1.0f) ? a : b;
  return fabsf(x - 1.0f) > fabsf(c - 1.0f) ? x : c;
}

void obs_world_shape_stretch(int type, const float size[4], const float by[3], float out[4]) {
  memcpy(out, size, 4 * sizeof(float));
  const float flat = pulled(by[0], by[2], 1.0f), all = pulled(by[0], by[1], by[2]);
  switch (type) {
  case SDF_TYPE_SPHERE: out[0] *= all; break;
  case SDF_TYPE_BOX:
    for (int a = 0; a < 3; ++a)
      out[a] *= by[a];
    out[3] = fminf(out[3], fminf(out[0], fminf(out[1], out[2])));
    break;
  case SDF_TYPE_CAPSULE:
  case SDF_TYPE_CYLINDER:
  case SDF_TYPE_RING:
    out[0] *= flat;
    out[1] *= by[1];
    break;
  case SDF_TYPE_THINGS: out[0] *= flat; break;
  default: return; /* land has no end to pull at */
  }
  for (int a = 0; a < (type == SDF_TYPE_SPHERE || type == SDF_TYPE_THINGS ? 1 : type == SDF_TYPE_BOX ? 3 : 2); ++a)
    out[a] = fminf(fmaxf(out[a], 0.01f), 500.0f);
}

bool obs_world_shape_extent(const SdfPrimitive *s, float half[3]) {
  const float r = s->size[0], h = s->size[1];
  switch (s->type) {
  case SDF_TYPE_SPHERE: half[0] = half[1] = half[2] = r; return true;
  case SDF_TYPE_BOX: memcpy(half, s->size, 3 * sizeof(float)); return true;
  case SDF_TYPE_CAPSULE: half[0] = half[2] = r, half[1] = r + h; return true;
  case SDF_TYPE_RING: half[0] = half[2] = r + h, half[1] = h; return true;
  case SDF_TYPE_CYLINDER: half[0] = half[2] = r, half[1] = h; return true;
  case SDF_TYPE_THINGS: half[0] = half[2] = r, half[1] = 2.0f; return true;
  default: return false;
  }
}

/// Adding

int obs_world_shape_add(int type, int operation) {
  static const struct { const char *name; float size[4], color[3]; } NEW[] = {
      [SDF_TYPE_SPHERE] = {"Ball", {1.0f}, {0.95f, 0.42f, 0.16f}},
      [SDF_TYPE_BOX] = {"Box", {0.9f, 0.9f, 0.9f, 0.12f}, {0.20f, 0.55f, 0.80f}},
      [SDF_TYPE_CAPSULE] = {"Pill", {0.5f, 1.0f}, {0.62f, 0.30f, 0.85f}},
      [SDF_TYPE_RING] = {"Ring", {1.2f, 0.3f}, {0.95f, 0.72f, 0.18f}},
      [SDF_TYPE_CYLINDER] = {"Drum", {0.8f, 0.8f, 0.08f}, {0.25f, 0.70f, 0.42f}}};
  if (type < 0 || type >= (int)(sizeof(NEW) / sizeof(NEW[0])) || !NEW[type].name || operation < SDF_OP_UNION || operation > SDF_OP_STAIN)
    return -1;
  if (!obs_field_gpu_shown()) {
    message(MSG_WARNING, "Only in a world that melts: in play, go through the green gate first");
    return -1;
  }
  float far = 0.0f;
  (void)obs_world_shape_under(camera.position, camera.front, 40.0f, &far);
  if (far >= 40.0f || far < 1.5f)
    far = 6.0f;
  const float at[3] = {camera.position[0] + far * camera.front[0], camera.position[1] + far * camera.front[1], camera.position[2] + far * camera.front[2]};
  char name[48];
  snprintf(name, sizeof(name), "%s%s", NEW[type].name, operation == SDF_OP_SMOOTH_SUBTRACT ? " cut out" : operation == SDF_OP_STAIN ? " of colour" : "");
  const int32_t i = obs_sdf_world_add(name, type, operation, at, NULL, NEW[type].size, NEW[type].color, 0.4f, 0.45f);
  if (i < 0) {
    message(MSG_WARNING, "There is no room for more shapes");
    return -1;
  }
  flushSdfSSBO();
  editor_select_sdf(i);
  return i;
}
