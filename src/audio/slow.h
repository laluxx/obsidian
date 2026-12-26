/// slow — sound at a hundredth of its speed: how it stands in the air, and how that bends light
#pragma once
#include <stdint.h>

/// Emission

#define OBS_SLOW_RATE 12000    /* samples a second of the sound itself */
#define OBS_SLOW_LINE 512      /* so many of them on their way, the newest first */
#define OBS_SLOW_STEP (343.0f / OBS_SLOW_RATE) /* metres between two of them */
#define OBS_SLOW_HEARD 8192    /* what is remembered of what was heard */

/* All of it is taken from what was heard: slowed down a hundred times it would
 * fall behind, so it leaps to what is new wherever that goes on the same way. */
typedef struct {
    float heard[OBS_SLOW_HEARD]; /* ring */
    float line[OBS_SLOW_LINE];   /* pressure, about -1..1 */
    uint64_t written;            /* into heard */
    double head;                 /* next to be sent out */
    uint64_t from;               /* what it leaves behind after a leap */
    int blend;                   /* samples of that still to go */
    float part;                  /* 0..1 of a step since the last went out */
    float usual, now;            /* loudness, slow and quick */
    float since, low;            /* seconds since a leap; filter */
    uint32_t thin, leaps;
} ObsSlow;

/* Mono at 48 kHz, in order. */
void obs_slow_hear(ObsSlow *slow, const float *mono, uint32_t count);
/* Lets it travel so many metres outwards. */
void obs_slow_travel(ObsSlow *slow, float metres, float seconds);

/// Light

/* What a ray gathers that passes a source at so many steps' distance: how far it
 * is turned away from it, and how much denser the air was. The integral along
 * the ray of a spherical wave, so rings are sharp just where they graze it. */
#define OBS_SLOW_RAYS 256
#define OBS_SLOW_RAY_STEP (2.0f * OBS_SLOW_STEP)
void obs_slow_rays(const ObsSlow *slow, float rays[OBS_SLOW_RAYS][2]);
/* Pressure so many metres from a source, before it thins out. */
float obs_slow_at(const ObsSlow *slow, float metres);
