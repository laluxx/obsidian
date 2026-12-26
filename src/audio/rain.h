/// rain — the sound of drops that landed, one by one, and of nothing else
#pragma once
#include "surface.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

/// Public interface

typedef struct {
    float radius;  /* metres */
    float speed;   /* m/s, on landing */
    float gain;    /* 1 at a metre or so */
    ObsSurface on; /* OBS_SURFACE_WATER rings, the others tick and pat */
} ObsRainDrop;

/* One place that drops are heard from. What is seen to land is posted by one
 * thread and played by another, a little scattered, because drops do not wait
 * for a frame. No memory is allocated and nothing locks. */
#define OBS_RAIN_POSTED 256u /* a power of two */
#define OBS_RAIN_RINGING 72u
typedef struct {
    ObsRainDrop posted[OBS_RAIN_POSTED];
    _Atomic uint32_t head, tail;
    /* The mixer's own. */
    struct {
        float re, im, turn, fade, bend; /* a tone, how it turns, falls and rises */
        float rise, soon;               /* so that nothing starts with a click */
        float hush, hush_fade, dull, low; /* the touch itself: a breath of noise */
        int32_t wait;
    } ringing[OBS_RAIN_RINGING];
    uint32_t next, random;
    float loud;
    float crowd; /* how much louder, for the drops there was no room for */
} ObsRain;

void obs_rain_start(ObsRain *rain, uint32_t seed);
/* False when more lands at once than anyone could tell apart. */
bool obs_rain_land(ObsRain *rain, const ObsRainDrop *drop);
/* An ObsVoiceFill: call from the audio thread. */
void obs_rain_fill(void *rain, float *mono, uint32_t frames);
/* The note of the bubble a drop leaves in water, in Hz. */
float obs_rain_note(float radius, float chance);
