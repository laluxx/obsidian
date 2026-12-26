/// liquid — what liquids sound like, bubble by bubble
#pragma once
#include "acoustics.h"
#include "foley.h"
#include <stdbool.h>
#include <stdint.h>

/// Matter

/* Water itself is all but silent. What is heard is the air it swallows: every
 * bubble closes with a jolt and rings at one pitch (Minnaert 1933), for as long
 * as sound, heat and viscosity leave it any energy. */
typedef struct {
    float density;    /* kg/m3 */
    float viscosity;  /* Pa s */
    float tension;    /* N/m */
    float sound;      /* speed of sound in it, m/s */
} ObsLiquid;
#define OBS_LIQUID_WATER ((ObsLiquid){998.0f, 0.001f, 0.0728f, 1482.0f})
#define OBS_LIQUID_HONEY ((ObsLiquid){1420.0f, 8.0f, 0.06f, 2030.0f})
#define OBS_LIQUID_LAVA ((ObsLiquid){2700.0f, 60.0f, 0.35f, 2400.0f})
#define OBS_LIQUID_MERCURY ((ObsLiquid){13534.0f, 0.00153f, 0.486f, 1450.0f})

/* Pitch of a bubble of `radius` metres, `depth` metres down. */
float obs_bubble_hz(const ObsLiquid *liquid, const ObsAir *air, float radius, float depth);
/* How fast it falls silent, 1/s. */
float obs_bubble_decay(const ObsLiquid *liquid, float hz, float radius);
/* A radius as breaking water makes them: many small ones, few large (Deane and
 * Stokes 2002). `most` is the largest there may be. */
float obs_bubble_radius(float most, ObsFoleySeed *seed);

/// One-shots, as in foley.h

uint32_t obs_liquid_bubble(const ObsLiquid *liquid, const ObsAir *air, float radius,
                           float depth, ObsFoleySeed *seed, float *mono);
/* A drop of `radius` metres falling into it at `speed` m/s. */
uint32_t obs_liquid_drop(const ObsLiquid *liquid, const ObsAir *air, float radius,
                         float speed, ObsFoleySeed *seed, float *mono);
/* Something `radius` metres wide and `density` kg/m3 heavy plunging in: the slap,
 * the cavity closing behind it, and all it threw up coming down again. */
uint32_t obs_liquid_plunge(const ObsLiquid *liquid, const ObsAir *air, float radius,
                           float density, float speed, ObsFoleySeed *seed, float *mono);

/// Flowing

/* What a flow is doing now. Any thread may write it; the mixer glides there. */
typedef struct {
    float bubbles;  /* born each second */
    float largest;  /* radius, metres */
    float spray;    /* 0..1: drops and foam too fine to be told apart */
    float rush;     /* 0..1: water rubbing on water, low and wide */
    float drops;    /* on something hard, each second */
    float level;
} ObsFlow;

#define OBS_STREAM_BUBBLES 96
/* Runs for ever, without a loop, and never allocates. Zero it, then start it. */
typedef struct {
    ObsLiquid liquid;
    ObsAir air;
    ObsFlow wanted;  /* atomic, field by field */
    /* The mixer's own. */
    ObsFlow now;
    ObsFoleySeed seed;
    struct { float y1, y2, c, rr, bend, in; } ring[OBS_STREAM_BUBBLES];
    uint32_t next;
    float due, drop_due, low[4], tick[2], tick_c, tick_rr, tick_in;
    float swell, swell_goal;
} ObsStream;
void obs_stream_start(ObsStream *stream, const ObsLiquid *liquid, uint32_t seed);
void obs_stream_set(ObsStream *stream, const ObsFlow *flow);
/* An ObsVoiceFill: call from the audio thread. */
void obs_stream_fill(void *stream, float *mono, uint32_t frames);

/* Flows worked out from what can be seen: `litres` a second falling `height`
 * metres into a pool, or running over stones. */
ObsFlow obs_flow_fall(const ObsLiquid *liquid, float litres, float height);
/* Surf: crest is 0..1, how much is breaking right now. */
ObsFlow obs_flow_surf(float height, float crest);
