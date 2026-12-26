/// museum_kit — the few sums every room of the museum needs
#pragma once
#include <math.h>
#include <stdint.h>

/* 0 below a, 1 above b, with no corners in between; a may be the larger. */
static inline float obs_smooth(float a, float b, float x) {
  const float t = fminf(fmaxf((x - a) / (b - a), 0.0f), 1.0f);
  return t * t * (3.0f - 2.0f * t);
}
/* What is left of a distance after `dt` at `rate` per second. */
static inline float obs_ease(float now, float want, float rate, float dt) {
  return now + (want - now) * (1.0f - expf(-rate * dt));
}
/* Metres outside of a rectangle on the ground; negative inside. */
static inline float obs_outside(float x, float z, float x0, float x1, float z0, float z1) {
  const float dx = fmaxf(x0 - x, x - x1), dz = fmaxf(z0 - z, z - z1);
  return dx > 0 && dz > 0 ? hypotf(dx, dz) : fmaxf(dx, dz);
}
static inline float obs_random01(uint32_t *state) {
  *state = *state * 1664525u + 1013904223u;
  return (float)(*state >> 8) / 16777216.0f;
}
/* A colour by its place on the wheel, 0..1, in light rather than in paint. */
static inline void obs_hue(float turn, float out[3]) {
  for (int a = 0; a < 3; ++a) {
    const float c = 0.5f + 0.5f * cosf(6.2831853f * (turn - (float)a / 3.0f));
    out[a] = 0.02f + 0.98f * c * c;
  }
}
