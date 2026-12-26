#ifndef _GNU_SOURCE
#define _GNU_SOURCE // pthread_timedjoin_np
#endif
#include "audio.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifdef OBS_AUDIO_CONTRACT_TEST
#include "audio_contract.h"
#else
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#endif
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <time.h>

#define MAX_BUFFERS 256

static ma_device *s_device;     // atomic; one that died may linger beside it
static ma_mutex   s_mutex;
static bool       s_initialized = false;

static AudioBuffer *s_buffers[MAX_BUFFERS];
static int          s_buffer_count = 0;
static AudioMixer   s_mixer;
static float        s_limit = 1.0f;
static uint32_t     s_beats;   // atomic: how often the device has asked for sound

/* Sound servers restart, close streams and lose devices without a word; the
 * device then stays "started" and simply never asks again. */
#define SILENT_SECONDS 0.6
static pthread_t       s_watch;
static pthread_mutex_t s_watch_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  s_watch_wake;
static bool            s_watching, s_watch_quit;

// Called on the audio thread. Mix all playing buffers into `output`.
static void data_callback(ma_device *device, void *output, const void *input,
                           ma_uint32 frame_count)
{
    (void)input;
    if (device != __atomic_load_n(&s_device, __ATOMIC_ACQUIRE)) {
        memset(output, 0, frame_count * AUDIO_CHANNELS * sizeof(float));
        return;
    }
    __atomic_fetch_add(&s_beats, 1u, __ATOMIC_RELAXED);

    float *out = (float *)output;
    // Zero the output first
    memset(out, 0, frame_count * AUDIO_CHANNELS * sizeof(float));

    ma_mutex_lock(&s_mutex);
    for (int i = 0; i < s_buffer_count; i++) {
        AudioBuffer *buf = s_buffers[i];
        if (!buf || !buf->playing) continue;
        /* A zero-length loop makes to_copy==0 forever. Fail closed in the
         * real-time callback even if a caller modified a buffer directly. */
        if (!buf->samples || !buf->frame_count ||
            buf->cursor >= buf->frame_count) {
            buf->playing = false;
            continue;
        }

        uint32_t frames_remaining = frame_count;
        uint32_t out_pos = 0;

        while (frames_remaining > 0) {
            uint32_t available = buf->frame_count - buf->cursor;
            uint32_t to_copy   = frames_remaining < available ? frames_remaining : available;

            float *src = buf->samples + buf->cursor * AUDIO_CHANNELS;
            for (uint32_t f = 0; f < to_copy * AUDIO_CHANNELS; f++) {
                out[out_pos * AUDIO_CHANNELS + f] += src[f] * buf->volume;
            }
            buf->cursor       += to_copy;
            out_pos           += to_copy;
            frames_remaining  -= to_copy;

            if (buf->cursor >= buf->frame_count) {
                if (buf->loop) {
                    buf->cursor = 0;
                } else {
                    buf->playing = false;
                    break;
                }
            }
        }
    }
    if (s_mixer) s_mixer(out, frame_count);
    ma_mutex_unlock(&s_mutex);

    /* Duck at once for a peak and recover over a quarter of a second, so a
     * pile of impacts gets dense instead of clipping. */
    float peak = 0.0f;
    for (uint32_t i = 0; i < frame_count * AUDIO_CHANNELS; i++) {
        if (!isfinite(out[i])) out[i] = 0.0f;
        peak = fmaxf(peak, fabsf(out[i]));
    }
    const float wanted = peak > 1.0f ? 1.0f / peak : 1.0f;
    if (wanted < s_limit) s_limit = wanted;
    if (s_limit < 1.0f) {
        const float recover = 1.0f / (0.25f * AUDIO_SAMPLE_RATE);
        for (uint32_t f = 0; f < frame_count; f++) {
            out[2 * f]     *= s_limit;
            out[2 * f + 1] *= s_limit;
            s_limit = fminf(s_limit + recover * (wanted - s_limit), wanted);
        }
    }
}

/// API

void audio_set_mixer(AudioMixer mixer) {
    if (!s_initialized) return;
    ma_mutex_lock(&s_mutex);
    s_mixer = mixer;
    ma_mutex_unlock(&s_mutex);
}

static bool open_device(void) {
    ma_device *device = calloc(1, sizeof(*device));
    if (!device) return false;
    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format   = ma_format_f32;
    cfg.playback.channels = AUDIO_CHANNELS;
    cfg.sampleRate        = AUDIO_SAMPLE_RATE;
    cfg.dataCallback      = data_callback;
    cfg.periodSizeInFrames = AUDIO_BUFFER_SIZE;
#ifdef OBS_AUDIO_CONTRACT_TEST
    ma_result opened = ma_device_init(NULL, &cfg, device);
#else
    cfg.periods = 4; /* rides out a scheduling hiccup */
    /* Once it has spoken through one server it waits for that one to return,
     * rather than settling for the backend that plays to nobody. */
    static ma_backend spoke;
    static bool known;
    ma_result opened = ma_device_init_ex(known ? &spoke : NULL, known ? 1 : 0, NULL,
                                         &cfg, device);
    if (opened == MA_SUCCESS && device->pContext->backend != ma_backend_null) {
        spoke = device->pContext->backend;
        known = true;
    }
#endif
    if (opened != MA_SUCCESS) {
        free(device);
        return false;
    }
    __atomic_store_n(&s_device, device, __ATOMIC_RELEASE);
    if (ma_device_start(device) != MA_SUCCESS) {
        __atomic_store_n(&s_device, NULL, __ATOMIC_RELEASE);
        ma_device_uninit(device);
        free(device);
        return false;
    }
    return true;
}

static void *close_device(void *device) {
    ma_device_uninit(device);
    free(device);
    return NULL;
}

/* Closing a device whose stream was taken away may never return, so nobody
 * waits for it longer than a moment. */
static void leave_device(void) {
    ma_device *device = __atomic_exchange_n(&s_device, NULL, __ATOMIC_ACQ_REL);
    if (!device) return;
#ifdef OBS_AUDIO_CONTRACT_TEST
    (void)close_device(device);
#else
    pthread_t closing;
    if (pthread_create(&closing, NULL, close_device, device) != 0) return;
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_nsec += 400000000;
    if (until.tv_nsec >= 1000000000) { until.tv_nsec -= 1000000000; ++until.tv_sec; }
    if (pthread_timedjoin_np(closing, NULL, &until) != 0) pthread_detach(closing);
#endif
}

bool audio_revive_if_silent(double now) {
    static uint32_t heard;
    static double since = -1.0;
    const uint32_t beats = __atomic_load_n(&s_beats, __ATOMIC_RELAXED);
    if (since < 0.0 || (s_device && beats != heard)) {
        heard = beats;
        since = now;
        return false;
    }
    if (now - since < SILENT_SECONDS) return false;
    if (s_device) {
        fprintf(stderr, "[Audio] the sound device went silent; opening it again\n");
        leave_device();
    }
    const bool open = open_device();
    heard = __atomic_load_n(&s_beats, __ATOMIC_RELAXED);
    since = now;
    return open;
}

#ifndef OBS_AUDIO_CONTRACT_TEST
static void *watch(void *unused) {
    (void)unused;
    struct timespec at;
    pthread_mutex_lock(&s_watch_lock);
    while (!s_watch_quit) {
        clock_gettime(CLOCK_MONOTONIC, &at);
        at.tv_nsec += 200000000;
        if (at.tv_nsec >= 1000000000) { at.tv_nsec -= 1000000000; ++at.tv_sec; }
        pthread_cond_timedwait(&s_watch_wake, &s_watch_lock, &at);
        if (s_watch_quit) break;
        pthread_mutex_unlock(&s_watch_lock);
        clock_gettime(CLOCK_MONOTONIC, &at);
        (void)audio_revive_if_silent((double)at.tv_sec + 1.0e-9 * (double)at.tv_nsec);
        pthread_mutex_lock(&s_watch_lock);
    }
    pthread_mutex_unlock(&s_watch_lock);
    return NULL;
}
#endif

bool audio_init(void) {
    if (s_initialized) return true;

    if (ma_mutex_init(&s_mutex) != MA_SUCCESS) return false;
    if (!open_device()) {
        ma_mutex_uninit(&s_mutex);
        return false;
    }
    s_initialized = true;
#ifndef OBS_AUDIO_CONTRACT_TEST
    pthread_condattr_t clock;
    pthread_condattr_init(&clock);
    pthread_condattr_setclock(&clock, CLOCK_MONOTONIC);
    pthread_cond_init(&s_watch_wake, &clock);
    pthread_condattr_destroy(&clock);
    s_watch_quit = false;
    s_watching = pthread_create(&s_watch, NULL, watch, NULL) == 0;
#endif
    return true;
}

void audio_shutdown(void) {
    if (!s_initialized) return;
    if (s_watching) {
        pthread_mutex_lock(&s_watch_lock);
        s_watch_quit = true;
        pthread_cond_signal(&s_watch_wake);
        pthread_mutex_unlock(&s_watch_lock);
        pthread_join(s_watch, NULL);
        s_watching = false;
    }
    leave_device();
    ma_mutex_uninit(&s_mutex);
    s_mixer = NULL;
    s_initialized = false;
}

AudioBuffer *audio_buffer_create(uint32_t frame_count) {
    if (!s_initialized || !frame_count) return NULL;
    AudioBuffer *buf = calloc(1, sizeof(*buf));
    if (!buf) return NULL;
    buf->samples = calloc((size_t)frame_count * AUDIO_CHANNELS, sizeof(float));
    if (!buf->samples) { free(buf); return NULL; }
    buf->frame_count = frame_count;
    buf->volume = 1.0f;

    ma_mutex_lock(&s_mutex);
    if (s_buffer_count == MAX_BUFFERS) {
        ma_mutex_unlock(&s_mutex);
        free(buf->samples);
        free(buf);
        return NULL;
    }
    s_buffers[s_buffer_count++] = buf;
    ma_mutex_unlock(&s_mutex);
    return buf;
}

void audio_buffer_destroy(AudioBuffer *buf) {
    if (!buf) return;
    if (s_initialized) ma_mutex_lock(&s_mutex);
    bool found = false;
    for (int i = 0; i < s_buffer_count; i++) {
        if (s_buffers[i] == buf) {
            s_buffers[i] = s_buffers[--s_buffer_count];
            s_buffers[s_buffer_count] = NULL;
            found = true;
            break;
        }
    }
    if (s_initialized) ma_mutex_unlock(&s_mutex);
    /* A duplicate/dangling pointer is not ours to destroy. */
    if (!found) return;
    free(buf->samples);
    free(buf);
}

void audio_buffer_fill(AudioBuffer *buf, const float *samples, uint32_t frame_count) {
    if (!s_initialized || !buf || !samples || !frame_count) return;
    ma_mutex_lock(&s_mutex);
    uint32_t copy = frame_count < buf->frame_count ? frame_count : buf->frame_count;
    if (buf->samples && copy)
        memcpy(buf->samples, samples, (size_t)copy * AUDIO_CHANNELS * sizeof(float));
    ma_mutex_unlock(&s_mutex);
}

void audio_buffer_fill_mono_i16(AudioBuffer *buf, const int16_t *samples,
                                uint32_t frame_count) {
    if (!s_initialized || !buf || !samples || !frame_count) return;
    ma_mutex_lock(&s_mutex);
    uint32_t copy = frame_count < buf->frame_count ? frame_count : buf->frame_count;
    if (buf->samples) {
        for (uint32_t i = 0; i < copy; ++i) {
            const float value = (float)samples[i] / 32768.0f;
            buf->samples[2 * i] = value;
            buf->samples[2 * i + 1] = value;
        }
    }
    ma_mutex_unlock(&s_mutex);
}

void audio_buffer_play(AudioBuffer *buf) {
    if (!s_initialized || !buf) return;
    ma_mutex_lock(&s_mutex);
    buf->cursor = 0;
    buf->playing = buf->samples && buf->frame_count != 0;
    ma_mutex_unlock(&s_mutex);
}

void audio_buffer_stop(AudioBuffer *buf) {
    if (!s_initialized || !buf) return;
    ma_mutex_lock(&s_mutex);
    buf->playing = false;
    ma_mutex_unlock(&s_mutex);
}

void audio_buffer_seek(AudioBuffer *buf, uint32_t frame) {
    if (!s_initialized || !buf) return;
    ma_mutex_lock(&s_mutex);
    buf->cursor = frame < buf->frame_count ? frame : 0;
    ma_mutex_unlock(&s_mutex);
}

void audio_buffer_set_volume(AudioBuffer *buf, float volume) {
    if (!s_initialized || !buf || !(volume >= 0.0f)) return;
    ma_mutex_lock(&s_mutex);
    buf->volume = volume;
    ma_mutex_unlock(&s_mutex);
}

// Minimal WAV loader (PCM 16-bit or 32-bit float)
AudioBuffer *audio_load_wav(const char *path) {
    if (!s_initialized || !path) return NULL;
    ma_decoder decoder;
    ma_decoder_config dcfg = ma_decoder_config_init(ma_format_f32, AUDIO_CHANNELS, AUDIO_SAMPLE_RATE);
    if (ma_decoder_init_file(path, &dcfg, &decoder) != MA_SUCCESS) {
        fprintf(stderr, "audio_load_wav: failed to open %s\n", path);
        return NULL;
    }

    ma_uint64 frame_count = 0;
    if (ma_decoder_get_length_in_pcm_frames(&decoder, &frame_count) != MA_SUCCESS ||
        frame_count == 0 || frame_count > UINT32_MAX) {
        ma_decoder_uninit(&decoder);
        return NULL;
    }
    AudioBuffer *buf = audio_buffer_create((uint32_t)frame_count);
    if (!buf) { ma_decoder_uninit(&decoder); return NULL; }
    ma_uint64 decoded = 0;
    ma_result result = ma_decoder_read_pcm_frames(&decoder, buf->samples,
                                                   frame_count, &decoded);
    ma_decoder_uninit(&decoder);
    if (result != MA_SUCCESS || decoded != frame_count) {
        audio_buffer_destroy(buf);
        return NULL;
    }
    return buf;
}
