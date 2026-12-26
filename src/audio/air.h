/// air — what a place sounds like when nothing happens in it, made as it goes
#pragma once
#include <stdatomic.h>
#include <stdint.h>

/// Public interface

#define OBS_AIR_NOTES 6
#define OBS_AIR_PARTS 3 /* voices to a note, a little apart */

/* A chord of quiet voices, each swelling in its own time, and moving air. */
typedef struct {
    float hz[OBS_AIR_NOTES]; /* 0 for a voice that is silent */
    float tone;              /* loudness of the chord, 0..1 */
    float breath;            /* loudness of the air, 0..1 */
    float bright;            /* of the air: 0 a cellar .. 1 a leak of steam */
    float pace;              /* swells a minute, some 2 to 10 */
} ObsAirTone;

/* One stream, for obs_voice_stream. It has no loop, so it never repeats, and it
 * may be given another place's tone at any time: every voice fades, is tuned
 * while nobody hears it, and comes back, one after the other. */
typedef struct {
    struct { _Atomic float hz[OBS_AIR_NOTES], tone, breath, bright, pace; } want;
    struct {
        float hz, level;
        float re[OBS_AIR_PARTS], im[OBS_AIR_PARTS], swell[OBS_AIR_PARTS], rate[OBS_AIR_PARTS];
    } notes[OBS_AIR_NOTES];
    float tone, breath, bright, low, lower, rest, gust, gust_to;
    uint32_t random;
} ObsAirStream;

void obs_air_start(ObsAirStream *air, uint32_t seed); /* silent until it is set */
void obs_air_set(ObsAirStream *air, const ObsAirTone *tone); /* owner thread; NULL is silence */
void obs_air_fill(void *air, float *mono, uint32_t frames);  /* audio thread */
