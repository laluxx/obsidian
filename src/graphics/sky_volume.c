/// sky_volume — baked sky visibility and one sun bounce for interiors
#include "sky_volume.h"
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RAYS 192
#define LEAF 2
#define MAX_WORKERS 8

/// Tracing

typedef struct {
  float min[3], max[3];
  uint32_t first, count; /* leaf range, or count 0 and the right child */
} Node;

typedef struct {
  const ObsSkyGrid *grid;
  const ObsSkyBox *boxes; /* reordered so that leaves are contiguous */
  const Node *nodes;
  size_t box_count;
  const ObsSkyLight *light;
  float to_sun[3];
  float (*directions)[3];
  float *visibility, *bounce;
  bool *solid;
  uint32_t first, step;
} Bake;

/* Median split on the longest axis; nodes are stored depth first. */
static uint32_t build_nodes(Node *nodes, uint32_t *used, ObsSkyBox *boxes,
                            uint32_t first, uint32_t count) {
  const uint32_t index = (*used)++;
  Node node = {{INFINITY, INFINITY, INFINITY},
               {-INFINITY, -INFINITY, -INFINITY}, first, count};
  for (uint32_t i = first; i < first + count; ++i)
    for (int a = 0; a < 3; ++a) {
      node.min[a] = fminf(node.min[a], boxes[i].min[a]);
      node.max[a] = fmaxf(node.max[a], boxes[i].max[a]);
    }
  if (count > LEAF) {
    int axis = 0;
    for (int a = 1; a < 3; ++a)
      if (node.max[a] - node.min[a] > node.max[axis] - node.min[axis])
        axis = a;
    for (uint32_t i = first + 1; i < first + count; ++i) { /* few boxes */
      const ObsSkyBox box = boxes[i];
      const float key = box.min[axis] + box.max[axis];
      uint32_t j = i;
      for (; j > first && boxes[j - 1].min[axis] + boxes[j - 1].max[axis] > key;
           --j)
        boxes[j] = boxes[j - 1];
      boxes[j] = box;
    }
    node.count = 0;
    build_nodes(nodes, used, boxes, first, count / 2);
    node.first = build_nodes(nodes, used, boxes, first + count / 2,
                             count - count / 2);
  }
  nodes[index] = node;
  return index;
}

/* Entry distance into a box, or INFINITY when missed or beyond `limit`. */
static inline float enter(const float min[3], const float max[3],
                          const float o[3], const float inv[3], float limit,
                          int *axis) {
  float near = -INFINITY, far = limit;
  for (int a = 0; a < 3; ++a) {
    const float t0 = (min[a] - o[a]) * inv[a], t1 = (max[a] - o[a]) * inv[a];
    const float in = t0 < t1 ? t0 : t1, out = t0 < t1 ? t1 : t0;
    if (in > near) {
      near = in;
      *axis = a;
    }
    if (out < far)
      far = out;
  }
  return near <= far && far > 0.0f ? near : INFINITY;
}

/* Nearest (or any) box entry along the ray; SIZE_MAX when it escapes. */
static size_t trace(const Bake *b, const float o[3], const float d[3],
                    float *distance, int *axis, bool any) {
  float best = 1.0e30f, inv[3];
  size_t hit = SIZE_MAX;
  uint32_t stack[32], depth = 0;
  for (int a = 0; a < 3; ++a)
    inv[a] = 1.0f / (fabsf(d[a]) > 1.0e-7f ? d[a] : copysignf(1.0e-7f, d[a]));
  if (b->box_count)
    stack[depth++] = 0;
  while (depth) {
    const uint32_t index = stack[--depth];
    const Node *node = &b->nodes[index];
    int entry = 0;
    if (enter(node->min, node->max, o, inv, best, &entry) == INFINITY)
      continue;
    if (!node->count) {
      stack[depth++] = node->first;
      stack[depth++] = index + 1;
      continue;
    }
    for (uint32_t i = node->first; i < node->first + node->count; ++i) {
      const float near =
          enter(b->boxes[i].min, b->boxes[i].max, o, inv, best, &entry);
      if (near < 1.0e-4f || near >= best) /* starting inside does not count */
        continue;
      best = near;
      hit = i;
      *axis = entry;
      if (any)
        return hit;
    }
  }
  *distance = best;
  return hit;
}

static bool inside_solid(const Bake *b, const float p[3]) {
  for (size_t i = 0; i < b->box_count; ++i) {
    const ObsSkyBox *box = &b->boxes[i];
    bool inside = true; /* probes grazing a face count as buried */
    for (int a = 0; a < 3; ++a)
      inside &= p[a] > box->min[a] - 0.01f && p[a] < box->max[a] + 0.01f;
    if (inside)
      return true;
  }
  return false;
}

static void bake_probe(const Bake *b, const float p[3], float vis[4],
                       float bounce[4]) {
  float open = 0.0f, dir[3] = {0}, light[3] = {0};
  uint32_t hits = 0;
  for (int r = 0; r < RAYS; ++r) {
    const float *d = b->directions[r];
    float distance;
    int axis = 0;
    const size_t hit = trace(b, p, d, &distance, &axis, false);
    if (hit == SIZE_MAX) {
      open += 1.0f;
      for (int a = 0; a < 3; ++a)
        dir[a] += d[a];
      continue;
    }
    ++hits;
    float normal[3] = {0};
    normal[axis] = d[axis] > 0.0f ? -1.0f : 1.0f;
    float sun = normal[axis] * b->to_sun[axis];
    if (sun > 0.0f) {
      float at[3];
      for (int a = 0; a < 3; ++a)
        at[a] = p[a] + d[a] * distance + normal[a] * 0.002f;
      float ignored;
      int ignored_axis;
      if (trace(b, at, b->to_sun, &ignored, &ignored_axis, true) != SIZE_MAX)
        sun = 0.0f;
    } else {
      sun = 0.0f;
    }
    for (int a = 0; a < 3; ++a) /* half the sky reaches a typical surface */
      light[a] += b->boxes[hit].albedo[a] *
                  (b->light->sun[a] * sun * 0.31830989f +
                   b->light->sky[a] * 0.5f);
  }
  vis[0] = open / RAYS;
  for (int a = 0; a < 3; ++a) {
    vis[1 + a] = 2.0f * dir[a] / RAYS;
    bounce[a] = hits ? light[a] / (float)hits : 0.0f;
  }
  bounce[3] = 1.0f;
}

static void *bake_worker(void *data) {
  const Bake *b = data;
  const ObsSkyGrid *g = b->grid;
  for (uint32_t z = b->first; z < g->size[2]; z += b->step)
    for (uint32_t y = 0; y < g->size[1]; ++y)
      for (uint32_t x = 0; x < g->size[0]; ++x) {
        const size_t i = ((size_t)z * g->size[1] + y) * g->size[0] + x;
        const float p[3] = {g->origin[0] + (float)x * g->cell,
                            g->origin[1] + (float)y * g->cell,
                            g->origin[2] + (float)z * g->cell};
        b->solid[i] = inside_solid(b, p);
        if (!b->solid[i])
          bake_probe(b, p, b->visibility + i * 4, b->bounce + i * 4);
      }
  return NULL;
}

/// Filtering

/* One binomial pass along an axis over open probes only. Walls at least a cell
 * thick hold a layer of solid probes, so nothing bleeds through them. */
static void smooth_axis(const Bake *b, float *data, float *scratch, int axis) {
  const uint32_t *n = b->grid->size;
  const size_t count = (size_t)n[0] * n[1] * n[2];
  const size_t stride = axis == 0 ? 1 : axis == 1 ? n[0] : (size_t)n[0] * n[1];
  memcpy(scratch, data, count * 4 * sizeof(float));
  for (size_t i = 0; i < count; ++i) {
    if (b->solid[i])
      continue;
    const uint32_t at = (uint32_t)(i / stride % n[axis]);
    float sum[4], weight = 2.0f;
    for (int c = 0; c < 4; ++c)
      sum[c] = 2.0f * scratch[i * 4 + c];
    for (int side = 0; side < 2; ++side) {
      if (side ? at + 1 >= n[axis] : at == 0)
        continue;
      const size_t j = side ? i + stride : i - stride;
      if (b->solid[j])
        continue;
      for (int c = 0; c < 4; ++c)
        sum[c] += scratch[j * 4 + c];
      weight += 1.0f;
    }
    for (int c = 0; c < 4; ++c)
      data[i * 4 + c] = sum[c] / weight;
  }
}

/// API

float obs_sky_visibility(const float probe[4], const float normal[3]) {
  const float v = probe[0] + probe[1] * normal[0] + probe[2] * normal[1] +
                  probe[3] * normal[2];
  return fminf(fmaxf(v, 0.0f), 1.0f);
}

bool obs_sky_volume_bake(const ObsSkyGrid *grid, const ObsSkyBox *boxes,
                         size_t box_count, const ObsSkyLight *light,
                         float *visibility, float *bounce) {
  if (!grid || !light || !visibility || !bounce || (box_count && !boxes) ||
      !(grid->cell > 0.0f))
    return false;
  const size_t count = (size_t)grid->size[0] * grid->size[1] * grid->size[2];
  if (!count || count > 4u << 20)
    return false;
  float directions[RAYS][3];
  for (int i = 0; i < RAYS; ++i) { /* even spiral over the whole sphere */
    const float y = 1.0f - 2.0f * ((float)i + 0.5f) / RAYS;
    const float r = sqrtf(1.0f - y * y), phi = (float)i * 2.39996323f;
    directions[i][0] = r * cosf(phi);
    directions[i][1] = y;
    directions[i][2] = r * sinf(phi);
  }
  ObsSkyBox *sorted = malloc((box_count + 1) * sizeof(*sorted));
  Node *nodes = malloc((2 * box_count + 1) * sizeof(*nodes));
  Bake bake = {.grid = grid,
               .boxes = sorted,
               .nodes = nodes,
               .box_count = box_count,
               .light = light,
               .directions = directions,
               .visibility = visibility,
               .bounce = bounce,
               .solid = calloc(count, sizeof(bool))};
  if (!bake.solid || !sorted || !nodes) {
    free(bake.solid);
    free(sorted);
    free(nodes);
    return false;
  }
  if (box_count) {
    uint32_t used = 0;
    memcpy(sorted, boxes, box_count * sizeof(*sorted));
    build_nodes(nodes, &used, sorted, 0, (uint32_t)box_count);
  }
  const float *s = light->sun_direction;
  const float length = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
  for (int a = 0; a < 3; ++a)
    bake.to_sun[a] = length > 0.0f ? -s[a] / length : 0.0f;
  memset(visibility, 0, count * 4 * sizeof(float));
  memset(bounce, 0, count * 4 * sizeof(float));

  /* Interleaved slices never share a probe, so the result is deterministic. */
  const long cores = sysconf(_SC_NPROCESSORS_ONLN);
  uint32_t workers = cores > 2 ? (uint32_t)(cores / 2) : 1u;
  if (workers > MAX_WORKERS)
    workers = MAX_WORKERS;
  Bake parts[MAX_WORKERS];
  pthread_t threads[MAX_WORKERS];
  bool started[MAX_WORKERS] = {0};
  for (uint32_t i = 0; i < workers; ++i) {
    parts[i] = bake;
    parts[i].first = i;
    parts[i].step = workers;
    started[i] =
        i && pthread_create(&threads[i], NULL, bake_worker, &parts[i]) == 0;
    if (i && !started[i])
      bake_worker(&parts[i]);
  }
  bake_worker(&parts[0]);
  for (uint32_t i = 1; i < workers; ++i)
    if (started[i])
      pthread_join(threads[i], NULL);
  float *scratch = malloc(count * 4 * sizeof(float));
  for (int axis = 0; scratch && axis < 3; ++axis) {
    smooth_axis(&bake, visibility, scratch, axis);
    smooth_axis(&bake, bounce, scratch, axis);
  }
  free(scratch);
  free(sorted);
  free(nodes);
  free(bake.solid);
  return true;
}
