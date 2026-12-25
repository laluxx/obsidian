/// view_fit — where a camera has to stand so that things fill part of a pane
#pragma once
#include <cglm/cglm.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct {
  float x, y, w, h; /* pixels, y up */
} ObsViewRect;

/* What is left of `pane` when `cover` lies over it: the largest whole
 * rectangle. Unchanged when they do not touch. */
ObsViewRect obs_view_uncovered(ObsViewRect pane, ObsViewRect cover);

/* The camera keeps its direction. `pane` is what it draws into, with `fov`
 * degrees over its height, and `free` the part of it that can be seen; the
 * points come to fill `share` of that, in its middle. None gets closer than
 * `nearest`. */
bool obs_view_fit(const vec3 front, const vec3 up, float fov, ObsViewRect pane,
                  ObsViewRect free, float share, float nearest,
                  vec3 const *points, size_t count, vec3 position);
