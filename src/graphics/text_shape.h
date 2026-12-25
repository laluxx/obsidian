/// text_shape — letters as triangles, for text that is part of the world
#pragma once
#include <cglm/cglm.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct {
  vec2 *points; /* three for each triangle, counterclockwise */
  size_t count, room;
  float caret[2]; /* where the next letter goes */
  vec2 low, high; /* of all lines, whether they have ink or not */
} ObsTextShape;

/* Centred on the origin, y up, a capital being one high. A newline, also
 * written \n, starts a line. `family` is anything Fontconfig knows or the path
 * of a font. An empty string is a shape with nothing but a caret. */
bool obs_text_shape(const char *family, const char *utf8, ObsTextShape *out);
void obs_text_shape_free(ObsTextShape *shape);
void obs_text_shape_shutdown(void);
