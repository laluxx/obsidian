/// optics — a ray of one colour among glass and mirrors, on a table
#include "optics.h"

#include <float.h>
#include <math.h>
#include <string.h>

float obs_optic_index(const ObsOptic *glass, float wavelength) {
  return glass->index + glass->disperse / (wavelength * wavelength);
}

void obs_optic_color(float w, float out[3]) {
  static const float middle[3][2] = {{0.615f, 0.060f}, {0.535f, 0.045f}, {0.450f, 0.033f}};
  for (int a = 0; a < 3; ++a) {
    const float t = (w - middle[a][0]) / middle[a][1];
    out[a] = expf(-0.5f * t * t);
  }
  const float violet = (w - 0.405f) / 0.022f;
  out[0] += 0.45f * expf(-0.5f * violet * violet);
  const float most = fmaxf(out[0], fmaxf(out[1], out[2]));
  for (int a = 0; a < 3; ++a)
    out[a] /= fmaxf(most, 1.0e-3f);
}

/* Where a ray meets an edge, and which way that edge looks. */
static float meet(const float a[2], const float b[2], const float p[2], const float d[2]) {
  const float ex = b[0] - a[0], ey = b[1] - a[1], cross = d[0] * ey - d[1] * ex;
  if (fabsf(cross) < 1.0e-9f)
    return FLT_MAX;
  const float px = a[0] - p[0], py = a[1] - p[1];
  const float t = (px * ey - py * ex) / cross, along = (px * d[1] - py * d[0]) / cross;
  return t > 1.0e-5f && along >= 0.0f && along <= 1.0f ? t : FLT_MAX;
}

int obs_optic_trace(const ObsOptic *things, int count, const float from[2], const float way[2],
                    float wavelength, const float low[2], const float high[2], float (*points)[2], int most) {
  float p[2] = {from[0], from[1]}, d[2] = {way[0], way[1]};
  const float length = hypotf(d[0], d[1]);
  int n = 0;
  if (most < 2 || length <= 0.0f)
    return 0;
  d[0] /= length;
  d[1] /= length;
  memcpy(points[n++], p, sizeof(p));
  while (n < most) {
    float nearest = FLT_MAX, normal[2] = {0, 0};
    const ObsOptic *thing = NULL;
    for (int i = 0; i < count; ++i)
      for (int k = 0; k < things[i].count; ++k) {
        const float *a = things[i].corner[k], *b = things[i].corner[(k + 1) % things[i].count];
        const float t = meet(a, b, p, d);
        if (t >= nearest)
          continue;
        const float edge = hypotf(b[0] - a[0], b[1] - a[1]);
        nearest = t;
        thing = &things[i];
        normal[0] = (b[1] - a[1]) / edge; /* outwards */
        normal[1] = (a[0] - b[0]) / edge;
      }
    float leaves = FLT_MAX;
    for (int a = 0; a < 2; ++a)
      if (d[a] != 0.0f)
        leaves = fminf(leaves, fmaxf(((d[a] > 0 ? high[a] : low[a]) - p[a]) / d[a], 0.0f));
    const float go = fminf(nearest, leaves);
    p[0] += d[0] * go;
    p[1] += d[1] * go;
    memcpy(points[n++], p, sizeof(p));
    if (!thing || leaves <= nearest)
      break;
    float facing = d[0] * normal[0] + d[1] * normal[1];
    const bool entering = facing < 0.0f;
    if (!entering) { /* look at it from the side the ray comes from */
      normal[0] = -normal[0];
      normal[1] = -normal[1];
      facing = -facing;
    }
    const float glass = obs_optic_index(thing, wavelength), ratio = entering ? 1.0f / glass : glass;
    const float left = 1.0f - ratio * ratio * (1.0f - facing * facing);
    const bool back = thing->mirror || left < 0.0f; /* silver, or total reflection */
    const float scale = back ? 1.0f : ratio, push = back ? -2.0f * facing : -ratio * facing - sqrtf(fmaxf(left, 0.0f));
    for (int a = 0; a < 2; ++a)
      d[a] = scale * d[a] + push * normal[a];
  }
  return n;
}
