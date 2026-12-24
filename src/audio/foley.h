/// foley — sounds computed from material, force and size as they happen
#pragma once
#include "surface.h"
#include <stdbool.h>
#include <stdint.h>

/// Public interface

/* Every function writes dry mono at AUDIO_SAMPLE_RATE and returns the frames
 * it used, at most OBS_FOLEY_FRAMES (or `frames` where that is a parameter).
 * The same arguments and seed always give the same sound. */
#define OBS_FOLEY_FRAMES 120000u /* 2.5 s */

typedef struct { uint32_t state; } ObsFoleySeed;

/* effort: 0 a careful creep .. 1 a sprint. It changes the timbre and the
 * timing of heel and toe, not only the level. */
uint32_t obs_foley_step(ObsSurface surface, float effort, ObsFoleySeed *seed,
                        float *mono);
uint32_t obs_foley_jump(ObsSurface surface, ObsFoleySeed *seed, float *mono);
/* fall: 0 a hop .. 1 a hard landing. */
uint32_t obs_foley_land(ObsSurface surface, float fall, ObsFoleySeed *seed,
                        float *mono);
/* A ball or crate striking a surface. speed in m/s; size in metres. */
uint32_t obs_foley_impact(ObsSurface surface, float speed, float size,
                          ObsFoleySeed *seed, float *mono);
/* A struck bar: metal rings, wood knocks, glass shimmers. */
uint32_t obs_foley_bar(ObsSurface material, float hz, float force,
                       ObsFoleySeed *seed, float *mono);
uint32_t obs_foley_button(bool down, ObsFoleySeed *seed, float *mono);
/* A soft chord that rises and fades, for changes of light and mood. */
uint32_t obs_foley_swell(float hz, float seconds, ObsFoleySeed *seed,
                         float *mono);
uint32_t obs_foley_bird(ObsFoleySeed *seed, float *mono);
/* Air pushed aside by something thrown. */
uint32_t obs_foley_whoosh(float effort, ObsFoleySeed *seed, float *mono);

/* Seamless loops. */
void obs_foley_wind(ObsFoleySeed seed, float *mono, uint32_t frames);
void obs_foley_crickets(ObsFoleySeed seed, float *mono, uint32_t frames);
void obs_foley_flame(ObsFoleySeed seed, float *mono, uint32_t frames);
void obs_foley_room(ObsFoleySeed seed, float *mono, uint32_t frames);
