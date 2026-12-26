/// optics — a ray of one colour among glass and mirrors, on a table
#pragma once
#include <stdbool.h>

/// Public interface

#define OBS_OPTIC_CORNERS 16
typedef struct {
  float corner[OBS_OPTIC_CORNERS][2]; /* convex, counterclockwise */
  int count;
  bool mirror;    /* silvered all around, else glass */
  float index;    /* of refraction, for infinitely long waves */
  float disperse; /* square micrometres: what 1/wavelength^2 adds to it */
} ObsOptic;

/* 0.38 violet .. 0.70 red, micrometres. */
float obs_optic_index(const ObsOptic *glass, float wavelength);
void obs_optic_color(float wavelength, float out[3]);

/* Follows a ray that starts in the open, until it leaves the table (low, high)
 * or `most` points are used. Returns how many points it goes through. */
int obs_optic_trace(const ObsOptic *things, int count, const float from[2], const float way[2],
                    float wavelength, const float low[2], const float high[2], float (*points)[2], int most);
