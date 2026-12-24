/// spatial — positioned voices heard through rooms, around corners, by two ears
#pragma once
#include "acoustics.h"
#include "surface.h"
#include <stdbool.h>
#include <stdint.h>

/// Public interface

/* Uses Steam Audio (HRTF, traced occlusion and reverb) when libphonon can be
 * loaded, otherwise a built-in panner, box occlusion and feedback reverb.
 * Call everything except obs_spatial_render from the owner thread. */
/* Also opens the audio device, unless OBSIDIAN_AUDIO=off: then the caller may
 * pull the mix with obs_spatial_render, as captures do. */
bool obs_spatial_init(void);
bool obs_spatial_init_offline(bool allow_steam); /* for tests and captures */
void obs_spatial_shutdown(void);
const char *obs_spatial_backend(void);

typedef struct { float min[3], max[3]; ObsSurface surface; } ObsAcousticBox;
/* What sound bounces off and hides behind. Copied; call at load time. */
void obs_spatial_set_world(const ObsAcousticBox *boxes, uint32_t count);

typedef struct { float position[3], forward[3], up[3]; } ObsListener;
/* Once per frame: moves the ears, traces occlusion, frees finished sounds. */
void obs_spatial_update(const ObsListener *listener, float delta_time);

typedef struct {
    float position[3];
    bool local;     /* inside the listener's head: no panning or distance */
    bool loop;
    float gain, pitch;  /* pitch 0 means 1 */
    float reach;    /* metres at which level starts to fall; 0 means 1 */
    float spread;   /* 0 a point, 1 all around, like wind; loops only */
    float reverb;   /* send level; negative for none, 0 means 1 */
} ObsVoiceDesc;

/* Air between a sound and the ears: it arrives late and shifted in pitch by
 * movement (at the speed of sound), and duller from afar (by absorption). */
void obs_spatial_set_air(const ObsAir *air);
ObsAir obs_spatial_air(void);

/* Handles are never reused while a sound plays; 0 is "no voice". The samples
 * are copied on play and shared by none, so callers may reuse their buffer. */
typedef uint32_t ObsVoice;
ObsVoice obs_voice_play(const float *mono, uint32_t frames,
                        const ObsVoiceDesc *desc);
void obs_voice_move(ObsVoice voice, const float position[3]);
void obs_voice_set(ObsVoice voice, float gain, float pitch);
void obs_voice_stop(ObsVoice voice); /* fades briefly */
bool obs_voice_playing(ObsVoice voice);

/* Compare the parts by ear: headphones model and room on or off. */
void obs_spatial_set_binaural(bool enabled);
void obs_spatial_set_reverb(float level);
void obs_spatial_set_volume(float level);

/* Adds interleaved stereo. The device callback uses this; tests may too. */
void obs_spatial_render(float *stereo, uint32_t frames);
