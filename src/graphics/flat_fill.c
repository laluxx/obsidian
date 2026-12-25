/// flat_fill — triangles for whatever closed lines enclose
#include "flat_fill.h"

#include <stdlib.h>

/// Lines

void obs_flat_line(ObsFlatEdges *all, float x0, float y0, float x1, float y1) {
  if (y0 == y1 || all->failed)
    return;
  if (all->count == all->room) {
    const size_t room = all->room ? all->room * 2 : 256;
    ObsFlatEdge *more = realloc(all->edges, room * sizeof(*more));
    if (!more) {
      all->failed = true;
      return;
    }
    all->edges = more;
    all->room = room;
  }
  all->edges[all->count++] = y1 > y0 ? (ObsFlatEdge){x0, y0, x1, y1, 1}
                                     : (ObsFlatEdge){x1, y1, x0, y0, -1};
}

void obs_flat_free(ObsFlatEdges *all) {
  free(all->edges);
  *all = (ObsFlatEdges){0};
}

/// Filling

static float across(const ObsFlatEdge *e, float y) {
  return y <= e->y0 ? e->x0
         : y >= e->y1
             ? e->x1
             : e->x0 + (e->x1 - e->x0) * (y - e->y0) / (e->y1 - e->y0);
}

static int by_height(const void *a, const void *b) {
  const float d = *(const float *)a - *(const float *)b;
  return (d > 0) - (d < 0);
}

/* Between two neighbouring corners nothing starts or ends, so there any figure
 * is a row of slanted slabs. Holes and overlaps need no care. */
bool obs_flat_fill(const ObsFlatEdges *all, bool (*put)(void *, float, float),
                   void *user) {
  if (all->failed)
    return false;
  if (!all->count)
    return true;
  float *heights = malloc(all->count * 2 * sizeof(*heights));
  const ObsFlatEdge **row = malloc(all->count * sizeof(*row));
  bool ok = heights && row;
  size_t levels = 0;
  for (size_t i = 0; ok && i < all->count; ++i) {
    heights[levels++] = all->edges[i].y0;
    heights[levels++] = all->edges[i].y1;
  }
  if (ok)
    qsort(heights, levels, sizeof(*heights), by_height);
  for (size_t l = 0; ok && l + 1 < levels; ++l) {
    const float a = heights[l], b = heights[l + 1], middle = (a + b) * 0.5f;
    if (b <= a)
      continue;
    size_t n = 0;
    for (size_t i = 0; i < all->count; ++i) {
      const ObsFlatEdge *e = &all->edges[i];
      if (e->y0 > a || e->y1 < b)
        continue;
      size_t j = n++;
      for (; j && across(row[j - 1], middle) > across(e, middle); --j)
        row[j] = row[j - 1];
      row[j] = e;
    }
    int turns = 0;
    const ObsFlatEdge *left = NULL;
    for (size_t i = 0; ok && i < n; ++i) {
      if (!turns)
        left = row[i];
      turns += row[i]->turn;
      if (turns)
        continue;
      const float x0 = across(left, a), x1 = across(row[i], a);
      const float x2 = across(row[i], b), x3 = across(left, b);
      if (x1 > x0)
        ok = put(user, x0, a) && put(user, x1, a) && put(user, x2, b);
      if (ok && x2 > x3)
        ok = put(user, x0, a) && put(user, x2, b) && put(user, x3, b);
    }
  }
  free(heights);
  free(row);
  return ok;
}
