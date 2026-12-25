/// foley — sounds computed from material, force and size as they happen
#pragma once
#include "acoustics.h"
#include "surface.h"
#include <stdbool.h>
#include <stdint.h>

/// Public interface

/* Every function writes dry mono at AUDIO_SAMPLE_RATE and returns the frames
 * it used, at most OBS_FOLEY_FRAMES (or `frames` where that is a parameter).
 * The same arguments and seed always give the same sound. */
#define OBS_FOLEY_FRAMES 120000u /* 2.5 s */

typedef struct { uint32_t state; } ObsFoleySeed;

/* What feet meet: a body that rings, and perhaps something loose on top. */
typedef struct {
    ObsBody body;
    ObsSurface surface;
} ObsGround;
ObsGround obs_foley_ground(ObsSurface surface); /* a typical one */

/* effort: 0 a careful creep .. 1 a sprint. It changes the timbre and the
 * timing of heel and toe, not only the level. */
uint32_t obs_foley_step(const ObsGround *ground, const ObsAir *air, float effort,
                        ObsFoleySeed *seed, float *mono);
uint32_t obs_foley_jump(const ObsGround *ground, const ObsAir *air,
                        ObsFoleySeed *seed, float *mono);
/* fall: 0 a hop .. 1 a hard landing. */
uint32_t obs_foley_land(const ObsGround *ground, const ObsAir *air, float fall,
                        ObsFoleySeed *seed, float *mono);
/* Two bodies meeting at a speed in m/s. Both ring, for as long and as high as
 * their matter and shape allow, and only as brightly as their contact is short. */
uint32_t obs_foley_hit(const ObsGround *struck, const ObsBody *striker,
                       const ObsAir *air, float speed, ObsFoleySeed *seed,
                       float *mono);
/* Something coming apart. How it cracks, tears or crumbles follows from what it
 * is made of; then every piece rings by itself, as its own size and shape allow,
 * in the given air. violence: 1 just broke .. 4 burst. */
uint32_t obs_foley_shatter(const ObsBody *whole, const ObsBody *pieces, uint32_t count,
                           uint32_t all, const ObsAir *air, float violence,
                           ObsFoleySeed *seed, float *mono);
/* Small things landing at almost the same time, each at its speed in m/s. */
#define OBS_FOLEY_LANDINGS 6
uint32_t obs_foley_landings(const ObsBody *things, const float *speeds, uint32_t count,
                            const ObsGround *on, const ObsAir *air, ObsFoleySeed *seed,
                            float *mono);
/* A bar tuned to a pitch: metal sings, wood knocks, glass shimmers. */
#define OBS_BAR_MODES 5
void obs_foley_bar_modes(const ObsMatter *matter, float hz, ObsMode modes[OBS_BAR_MODES]);
uint32_t obs_foley_bar(const ObsMatter *matter, float hz, float force,
                       ObsFoleySeed *seed, float *mono);
uint32_t obs_foley_button(bool down, ObsFoleySeed *seed, float *mono);
/* A soft chord that rises and fades, for changes of light and mood. */
uint32_t obs_foley_swell(float hz, float seconds, ObsFoleySeed *seed,
                         float *mono);
uint32_t obs_foley_bird(ObsFoleySeed *seed, float *mono);
/* Air torn by something `size` metres wide thrown at a speed in m/s. */
uint32_t obs_foley_flight(float speed, float size, const ObsAir *air,
                          ObsFoleySeed *seed, float *mono);

/* Seamless loops. */
void obs_foley_wind(ObsFoleySeed seed, float *mono, uint32_t frames);
void obs_foley_crickets(ObsFoleySeed seed, float *mono, uint32_t frames);
void obs_foley_flame(ObsFoleySeed seed, float *mono, uint32_t frames);
void obs_foley_room(ObsFoleySeed seed, float *mono, uint32_t frames);
/* A V8 idling at some 700 turns a minute; raise the pitch to rev it. */
void obs_foley_engine(ObsFoleySeed seed, float *mono, uint32_t frames);
/* Drums, bass and chords at 120 beats a minute, as a small speaker gives it.
 * Loops when `frames` holds whole bars of two seconds. */
void obs_foley_groove(ObsFoleySeed seed, float *mono, uint32_t frames);
