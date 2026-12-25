/// flat_fill — triangles for whatever closed lines enclose
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct {
  float x0, y0, x1, y1; /* y0 < y1 */
  int turn;             /* +1 where the line went up */
} ObsFlatEdge;

typedef struct {
  ObsFlatEdge *edges;
  size_t count, room;
  bool failed; /* out of memory */
} ObsFlatEdges;

/* One straight piece. Lines may come in any order, and cross. Corners that are
 * meant to be level must have the same y to the bit: round it. */
void obs_flat_line(ObsFlatEdges *all, float x0, float y0, float x1, float y1);
/* `put` gets three corners for each triangle, counterclockwise. Whatever lines
 * go around is filled, unless others go around it the other way. */
bool obs_flat_fill(const ObsFlatEdges *all, bool (*put)(void *user, float x, float y),
                   void *user);
void obs_flat_free(ObsFlatEdges *all);
