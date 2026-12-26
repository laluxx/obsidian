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
    bool wet;       /* made in the water: clear below the surface, faint above */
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
/* A sound without an end or a loop: `fill` writes the next `frames` samples at
 * most OBS_VOICE_CHUNK at a time, on the audio thread, so it may not allocate,
 * lock or log. `state` stays the caller's, and is in use until obs_voice_end. */
#define OBS_VOICE_CHUNK 256u
typedef void (*ObsVoiceFill)(void *state, float *mono, uint32_t frames);
ObsVoice obs_voice_stream(ObsVoiceFill fill, void *state, const ObsVoiceDesc *desc);
void obs_voice_end(ObsVoice voice); /* at once; `state` is free when it returns */
void obs_voice_move(ObsVoice voice, const float position[3]);
void obs_voice_set(ObsVoice voice, float gain, float pitch);
void obs_voice_stop(ObsVoice voice); /* fades briefly */
bool obs_voice_playing(ObsVoice voice);

/* 0 with the ears in the air, 1 with them under water, where what is above comes
 * dull and faint, what is below comes clear, and nothing has a direction: sound
 * passes the head too fast. */
void obs_spatial_set_immersed(float amount);

/* Compare the parts by ear: headphones model and room on or off. */
void obs_spatial_set_binaural(bool enabled);
void obs_spatial_set_reverb(float level);
void obs_spatial_set_volume(float level);
/* How loud each band of what is heard is right now, from 40 Hz to 12 kHz in
 * equal steps; it rises at once and falls slowly, for meters. */
#define OBS_SPATIAL_BANDS 16
void obs_spatial_bands(float levels[OBS_SPATIAL_BANDS]);
/* What is heard itself, in mono: up to `most` samples since `cursor`, which moves
 * on. Whoever comes too late has missed some. */
uint32_t obs_spatial_heard(uint64_t *cursor, float *mono, uint32_t most);

/* Adds interleaved stereo. The device callback uses this; tests may too. */
void obs_spatial_render(float *stereo, uint32_t frames);
