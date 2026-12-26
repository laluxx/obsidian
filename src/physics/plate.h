/// plate — a square plate that is made to sing, and where sand comes to rest on it
#pragma once
#include <stddef.h>
#include <stdint.h>

/// Public interface

/* One way of its to swing: m and n half waves, and the same the other way round,
 * added or taken away. */
typedef struct { int m, n, sign; float hz; } ObsPlateMode;
#define OBS_PLATE_MODES 12

/* The ones that make a figure worth seeing, from low to high, for a free plate
 * of steel. Returns how many. */
int obs_plate_modes(float side, float thick, ObsPlateMode modes[OBS_PLATE_MODES]);
/* How far it swings at a point, x and y 0..1: -2 .. 2, and 0 where sand can lie. */
float obs_plate_at(const ObsPlateMode *mode, float x, float y);
/* How much of its resonance is reached at `hz`, 0..1. */
float obs_plate_answers(const ObsPlateMode *mode, float hz);
/* The one that answers best, and by how much. */
int obs_plate_loudest(const ObsPlateMode *modes, int count, float hz, float *much);
/* Shakes grains until none is thrown any more: each ends on a line of rest. */
void obs_plate_settle(const ObsPlateMode *mode, float (*grains)[2], size_t count, uint32_t seed);
