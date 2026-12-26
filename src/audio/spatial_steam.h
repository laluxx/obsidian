/// spatial_steam — Steam Audio backend for spatial.c, loaded at run time
#pragma once
#include "spatial.h"

/// Subsystem interface

#define OBS_SPATIAL_BLOCK 512
#define OBS_SPATIAL_VOICES 48

typedef struct {
    bool active;
    float position[3];
    float distance_gain;
} ObsSteamVoice;

bool obs_steam_open(void);
void obs_steam_close(void);
bool obs_steam_set_world(const ObsAcousticBox *boxes, uint32_t count);
/* Owner thread: traces occlusion now and asks the worker for a new room. */
void obs_steam_simulate(const ObsListener *ears,
                        const ObsSteamVoice voices[OBS_SPATIAL_VOICES]);
/* Mixer, with spatial.c's lock held. */
void obs_steam_publish(void); /* makes the last simulation audible */
void obs_steam_voice_reset(uint32_t voice);
void obs_steam_room_reset(void); /* forgets what still echoes */
void obs_steam_voice_apply(uint32_t voice, const float *mono,
                           const float direction[3], float placed, float *left,
                           float *right, float *openness);
void obs_steam_reverb_apply(const float *send, const ObsListener *ears,
                            bool binaural, float level, float *left, float *right);
