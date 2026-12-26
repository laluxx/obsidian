/// audio — audio subsystem
#pragma once
#include <stdint.h>
#include <stdbool.h>

/// Public interface

#define AUDIO_SAMPLE_RATE   48000
#define AUDIO_CHANNELS      2
#define AUDIO_BUFFER_SIZE   512    // frames; ~11 ms so foley stays in sync

// A buffer of PCM float samples you fill yourself
typedef struct {
    float   *samples;     // interleaved stereo: [L, R, L, R, ...]
    uint32_t frame_count; // total frames (samples / AUDIO_CHANNELS)
    uint32_t cursor;      // playback position in frames
    bool     loop;
    bool     playing;
    float    volume;      // 0.0 - 1.0
} AudioBuffer;

bool audio_init(void);
void audio_shutdown(void);
/* Opens the device again when it has stopped asking for sound; true when it did.
 * A thread of its own calls this, `now` being any steady clock in seconds. */
bool audio_revive_if_silent(double now);

AudioBuffer *audio_buffer_create(uint32_t frame_count);
void         audio_buffer_destroy(AudioBuffer *buf);

void         audio_buffer_fill(AudioBuffer *buf, const float *samples, uint32_t frame_count);
void         audio_buffer_fill_mono_i16(AudioBuffer *buf, const int16_t *samples,
                                        uint32_t frame_count);
void audio_buffer_play(AudioBuffer *buf);
void audio_buffer_stop(AudioBuffer *buf);
void audio_buffer_seek(AudioBuffer *buf, uint32_t frame);
void audio_buffer_set_volume(AudioBuffer *buf, float volume);

AudioBuffer *audio_load_wav(const char *path);

/* A generator that adds interleaved stereo after the buffers, on the audio
 * thread. When this returns, the previous generator is no longer running. */
typedef void (*AudioMixer)(float *stereo, uint32_t frames);
void audio_set_mixer(AudioMixer mixer);
