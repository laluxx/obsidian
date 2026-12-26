/// spatial — positioned voices heard through rooms, around corners, by two ears
#include "spatial.h"
#include "audio.h"
#include "spatial_steam.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLOCK OBS_SPATIAL_BLOCK
#define VOICES OBS_SPATIAL_VOICES
#define RATE ((float)AUDIO_SAMPLE_RATE)
#define EAR_DELAY 64u  /* samples of history for interaural delay */
#define LINES 8
#define LINE_FRAMES 4096u
#define PROBES 32
#define RING 8192u        /* what a live voice has written, and just played */
#define RING_FAR 2311u    /* how far behind its second ear listens */

/// State

typedef enum { FREE, PLAYING, FINISHED } VoiceState;

typedef struct {
    VoiceState state;
    uint32_t generation;
    float *samples; /* owned; released by the owner thread */
    ObsVoiceFill fill; /* live: `samples` is a ring, `written` counts frames */
    void *live;
    uint64_t written;
    uint32_t frames;
    double cursor;  /* negative while the sound is still on its way */
    ObsVoiceDesc desc;
    float gain, target; /* the mixer glides from one to the other */
    bool stopping, fresh;
    /* What the air does to it, each gliding to its goal. */
    float distance; /* when last measured; negative before that */
    float shift, shift_goal;   /* of pitch, by movement */
    float clear, clear_goal;   /* one-pole coefficient; 1 passes everything */
    float dulled, dulled_far;
    /* Built-in panner. */
    float distance_gain, openness;
    float history[EAR_DELAY];
    uint32_t history_at;
    float ear_gain[2], ear_low[2], muffle;
} Voice;

static Voice s_voices[VOICES];
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static ObsListener s_ears = {.forward = {0, 0, -1}, .up = {0, 1, 0}};
static ObsAcousticBox *s_boxes;
static uint32_t s_box_count;
static bool s_ready, s_steam, s_device, s_binaural = true;
static ObsAir s_air = OBS_AIR_DEFAULT;
static float s_immersed; /* atomic */
static float s_under;    /* the mixer's, gliding there */
static float s_reverb = 1.0f, s_volume = 1.0f;
static float s_pending[BLOCK * 2];
static uint32_t s_pending_at = BLOCK;

/* Fallback reverb: eight delays mixed by a Hadamard matrix. */
static float s_boom, s_boom_low;
static float s_lines[LINES][LINE_FRAMES], s_damp[LINES];
static uint32_t s_line_at;
static float s_room_decay = 0.8f, s_room_level;

/// Geometry

static float dot3(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* Distance along a ray at which it enters a box, or `limit`. */
static float enter_box(const ObsAcousticBox *b, const float from[3],
                       const float dir[3], float limit) {
    float near = 0.0f, far = limit;
    for (int a = 0; a < 3; ++a) {
        if (fabsf(dir[a]) < 1.0e-7f) {
            if (from[a] < b->min[a] || from[a] > b->max[a]) return limit;
            continue;
        }
        float t0 = (b->min[a] - from[a]) / dir[a];
        float t1 = (b->max[a] - from[a]) / dir[a];
        if (t0 > t1) { const float t = t0; t0 = t1; t1 = t; }
        near = fmaxf(near, t0);
        far = fminf(far, t1);
        if (near >= far) return limit;
    }
    return near > 1.0e-3f ? near : limit;
}

static bool blocked(const float from[3], const float to[3]) {
    float dir[3];
    for (int a = 0; a < 3; ++a) dir[a] = to[a] - from[a];
    for (uint32_t b = 0; b < s_box_count; ++b)
        if (enter_box(&s_boxes[b], from, dir, 1.0f) < 0.98f) return true;
    return false;
}

/* The share of a small sphere around the source that the listener can see. */
static float see(const float ears[3], const float source[3]) {
    static const float around[7][3] = {{0, 0, 0},    {.5f, 0, 0}, {-.5f, 0, 0},
                                       {0, .5f, 0},  {0, -.5f, 0}, {0, 0, .5f},
                                       {0, 0, -.5f}};
    int clear = 0;
    for (int i = 0; i < 7; ++i) {
        const float p[3] = {source[0] + around[i][0], source[1] + around[i][1],
                            source[2] + around[i][2]};
        clear += !blocked(ears, p);
    }
    return (float)clear / 7.0f;
}

/* Reverb time and level from the free paths around the listener. */
static void measure_room(const float ears[3], float *decay, float *level) {
    float path = 0.0f;
    int hits = 0;
    for (int i = 0; i < PROBES; ++i) {
        const float y = 1.0f - 2.0f * ((float)i + 0.5f) / PROBES;
        const float r = sqrtf(1.0f - y * y), a = 2.39996323f * (float)i;
        const float dir[3] = {r * cosf(a), y, r * sinf(a)};
        float t = 30.0f;
        for (uint32_t b = 0; b < s_box_count; ++b)
            t = enter_box(&s_boxes[b], ears, dir, t);
        if (t < 30.0f) {
            path += t;
            ++hits;
        }
    }
    const float closed = (float)hits / PROBES;
    const float mean = hits ? path / (float)hits : 0.0f;
    *decay = fminf(0.12f + 0.55f * mean * closed * closed, 2.2f);
    *level = closed * closed * 0.55f;
}

/// Lifecycle

bool obs_spatial_init_offline(bool allow_steam) {
    if (s_ready) return true;
    memset(s_voices, 0, sizeof(s_voices));
    memset(s_lines, 0, sizeof(s_lines));
    memset(s_damp, 0, sizeof(s_damp));
    s_line_at = 0;
    s_pending_at = BLOCK;
    s_steam = allow_steam && obs_steam_open();
    s_ready = true;
    return true;
}

bool obs_spatial_init(void) {
    if (s_ready) return true;
    const char *audio = getenv("OBSIDIAN_AUDIO");
    if (audio && !strcmp(audio, "off")) return obs_spatial_init_offline(true);
    if (!audio_init()) return false;
    obs_spatial_init_offline(true);
    audio_set_mixer(obs_spatial_render);
    s_device = true;
    return true;
}

void obs_spatial_shutdown(void) {
    if (!s_ready) return;
    if (s_device) audio_set_mixer(NULL); /* returns once the callback is out */
    pthread_mutex_lock(&s_lock);
    s_ready = s_device = false;
    for (int i = 0; i < VOICES; ++i) free(s_voices[i].samples);
    memset(s_voices, 0, sizeof(s_voices));
    pthread_mutex_unlock(&s_lock);
    if (s_steam) obs_steam_close();
    s_steam = false;
    free(s_boxes);
    s_boxes = NULL;
    s_box_count = 0;
}

const char *obs_spatial_backend(void) {
    return !s_ready ? "off" : s_steam ? "Steam Audio" : "built-in";
}

void obs_spatial_set_world(const ObsAcousticBox *boxes, uint32_t count) {
    if (!s_ready) return;
    ObsAcousticBox *copy = count ? malloc(count * sizeof(*copy)) : NULL;
    if (count && !copy) return;
    if (count) memcpy(copy, boxes, count * sizeof(*copy));
    pthread_mutex_lock(&s_lock); /* the mixer must not touch a changing scene */
    free(s_boxes);
    s_boxes = copy;
    s_box_count = count;
    if (s_steam && !obs_steam_set_world(boxes, count))
        fprintf(stderr, "[Audio] Steam Audio rejected the scene; no occlusion\n");
    pthread_mutex_unlock(&s_lock);
}

/// Voices

static Voice *lookup(ObsVoice handle) {
    const uint32_t index = handle % VOICES;
    Voice *v = &s_voices[index];
    return handle && v->state == PLAYING && v->generation == handle / VOICES
               ? v : NULL;
}

/* Coefficient of a one-pole filter that loses 3 dB where the air does. */
static float clarity(const ObsAir *air, float metres) {
    const float hz = obs_air_cutoff(air, metres);
    return hz >= 19900.0f ? 1.0f : 1.0f - expf(-6.2831853f * hz / RATE);
}

/* Takes `samples` over. */
static ObsVoice start(float *samples, uint32_t frames, ObsVoiceFill fill,
                      void *live, const ObsVoiceDesc *desc) {
    pthread_mutex_lock(&s_lock);
    int slot = -1;
    double oldest = -INFINITY;
    for (int i = 0; i < VOICES; ++i) {
        const Voice *v = &s_voices[i];
        if (v->state != PLAYING) {
            slot = i;
            break;
        }
        /* Nothing free: replace whatever one-shot has played longest. */
        if (!v->desc.loop && v->cursor > oldest) {
            oldest = v->cursor;
            slot = i;
        }
    }
    ObsVoice handle = 0;
    if (slot >= 0) {
        Voice *v = &s_voices[slot];
        const uint32_t generation = (v->generation + 1u) & 0x3FFFFFFu;
        float *old = v->samples;
        *v = (Voice){.state = PLAYING,
                     .generation = generation ? generation : 1u,
                     .samples = samples,
                     .frames = frames,
                     .fill = fill,
                     .live = live,
                     .desc = *desc,
                     .fresh = true,
                     .distance = -1.0f,
                     .shift = 1.0f, .shift_goal = 1.0f,
                     .clear = 1.0f, .clear_goal = 1.0f,
                     .distance_gain = 1.0f,
                     .openness = 1.0f};
        if (v->desc.pitch <= 0.0f) v->desc.pitch = 1.0f;
        if (v->desc.reach <= 0.0f) v->desc.reach = 1.0f;
        if (v->desc.reverb == 0.0f) v->desc.reverb = 1.0f;
        if (!desc->loop && !desc->local) {
            float away = 0.0f;
            for (int a = 0; a < 3; ++a)
                away += powf(desc->position[a] - s_ears.position[a], 2.0f);
            away = fminf(sqrtf(away), 100.0f);
            v->cursor = -(double)(away / obs_air_speed(&s_air) * RATE);
            v->clear = v->clear_goal = clarity(&s_air, away);
        }
        v->gain = desc->loop ? 0.0f : desc->gain;
        v->target = desc->gain;
        samples = old;
        handle = v->generation * VOICES + (uint32_t)slot;
    }
    pthread_mutex_unlock(&s_lock);
    free(samples);
    return handle;
}

ObsVoice obs_voice_play(const float *mono, uint32_t frames,
                        const ObsVoiceDesc *desc) {
    if (!s_ready || !mono || !frames || !desc) return 0;
    float *samples = malloc(frames * sizeof(*samples));
    if (!samples) return 0;
    memcpy(samples, mono, frames * sizeof(*samples));
    return start(samples, frames, NULL, NULL, desc);
}

ObsVoice obs_voice_stream(ObsVoiceFill fill, void *state, const ObsVoiceDesc *desc) {
    if (!s_ready || !fill || !desc) return 0;
    float *ring = calloc(RING, sizeof(*ring));
    if (!ring) return 0;
    ObsVoiceDesc lasting = *desc;
    lasting.loop = true; /* never robbed of its slot, and may be wide */
    return start(ring, RING, fill, state, &lasting);
}

void obs_voice_end(ObsVoice handle) {
    pthread_mutex_lock(&s_lock);
    Voice *v = lookup(handle);
    if (v) {
        v->state = FINISHED;
        v->fill = NULL;
    }
    pthread_mutex_unlock(&s_lock);
}

void obs_voice_move(ObsVoice handle, const float position[3]) {
    pthread_mutex_lock(&s_lock);
    Voice *v = lookup(handle);
    if (v) memcpy(v->desc.position, position, sizeof(v->desc.position));
    pthread_mutex_unlock(&s_lock);
}

void obs_voice_set(ObsVoice handle, float gain, float pitch) {
    pthread_mutex_lock(&s_lock);
    Voice *v = lookup(handle);
    if (v && !v->stopping) {
        v->target = fmaxf(gain, 0.0f);
        if (pitch > 0.0f) v->desc.pitch = pitch;
    }
    pthread_mutex_unlock(&s_lock);
}

void obs_voice_stop(ObsVoice handle) {
    pthread_mutex_lock(&s_lock);
    Voice *v = lookup(handle);
    if (v) {
        v->stopping = true;
        v->target = 0.0f;
    }
    pthread_mutex_unlock(&s_lock);
}

bool obs_voice_playing(ObsVoice handle) {
    pthread_mutex_lock(&s_lock);
    const bool playing = lookup(handle) != NULL;
    pthread_mutex_unlock(&s_lock);
    return playing;
}

void obs_spatial_set_air(const ObsAir *air) {
    if (!air) return;
    pthread_mutex_lock(&s_lock);
    s_air = *air;
    pthread_mutex_unlock(&s_lock);
}
ObsAir obs_spatial_air(void) { return s_air; }
void obs_spatial_set_immersed(float amount) {
    amount = fminf(fmaxf(amount, 0.0f), 1.0f);
    __atomic_store(&s_immersed, &amount, __ATOMIC_RELAXED);
}
void obs_spatial_set_binaural(bool enabled) { s_binaural = enabled; }
void obs_spatial_set_reverb(float level) { s_reverb = fmaxf(level, 0.0f); }
void obs_spatial_set_volume(float level) { s_volume = fmaxf(level, 0.0f); }

/// Listener

void obs_spatial_update(const ObsListener *listener, float delta_time) {
    if (!s_ready || !listener) return;
    ObsSteamVoice seen[VOICES] = {0};
    float *garbage[VOICES] = {0};
    float away[VOICES] = {0};
    pthread_mutex_lock(&s_lock);
    s_ears = *listener;
    for (int i = 0; i < VOICES; ++i) {
        Voice *v = &s_voices[i];
        if (v->state == FINISHED) {
            garbage[i] = v->samples;
            v->samples = NULL;
            v->state = FREE;
        }
        if (v->state != PLAYING || v->desc.local) continue;
        float to[3];
        for (int a = 0; a < 3; ++a)
            to[a] = v->desc.position[a] - listener->position[a];
        const float distance = sqrtf(dot3(to, to));
        away[i] = distance;
        seen[i].active = true;
        seen[i].distance_gain = v->desc.reach / fmaxf(distance, v->desc.reach);
        memcpy(seen[i].position, v->desc.position, sizeof(seen[i].position));
    }
    pthread_mutex_unlock(&s_lock);
    for (int i = 0; i < VOICES; ++i) free(garbage[i]);

    /* Rays are traced outside the lock, so the mixer never waits for them. */
    float openness[VOICES], decay = 0.0f, level = 0.0f, clear[VOICES];
    const ObsAir air = s_air; /* written only by this thread */
    const float speed = obs_air_speed(&air);
    for (int i = 0; i < VOICES; ++i)
        clear[i] = seen[i].active ? clarity(&air, away[i]) : 1.0f;
    if (s_steam) {
        obs_steam_simulate(listener, seen);
    } else {
        for (int i = 0; i < VOICES; ++i)
            openness[i] = seen[i].active ? see(listener->position, seen[i].position)
                                         : 1.0f;
        measure_room(listener->position, &decay, &level);
    }
    pthread_mutex_lock(&s_lock);
    if (s_steam) obs_steam_publish();
    for (int i = 0; i < VOICES; ++i) {
        s_voices[i].distance_gain = seen[i].active ? seen[i].distance_gain : 1.0f;
        if (!s_steam) s_voices[i].openness = openness[i];
        if (seen[i].active) {
            Voice *v = &s_voices[i];
            const float recede = v->distance >= 0.0f && delta_time > 1.0e-4f
                                     ? (away[i] - v->distance) / delta_time : 0.0f;
            /* Nothing here flies that fast: somebody was put elsewhere. */
            v->shift_goal = fabsf(recede) < 45.0f ? speed / (speed + recede) : 1.0f;
            v->clear_goal = clear[i];
            v->distance = away[i];
        }
    }
    if (!s_steam) {
        const float k = 1.0f - expf(-4.0f * fmaxf(delta_time, 0.0f));
        s_room_decay += (decay - s_room_decay) * k;
        s_room_level += (level - s_room_level) * k;
    }
    pthread_mutex_unlock(&s_lock);
}

/// Built-in panner and reverb

static void pan(Voice *v, const float *mono, const float direction[3],
                float *left, float *right) {
    /* Ears hear late, quiet and dull on the far side of the head. */
    const float side = s_binaural ? direction[0] : 0.0f;
    const float behind = s_binaural ? 0.5f * (1.0f + direction[2]) : 0.0f;
    const float open = v->openness;
    const float cut = (0.16f + 0.84f * open) * (1.0f - 0.30f * behind);
    const float level = v->distance_gain * (0.22f + 0.78f * open);
    float *ear[2] = {left, right};
    for (int e = 0; e < 2; ++e) {
        const float away = e ? -side : side; /* + when the source is opposite */
        const float shade = fmaxf(away, 0.0f);
        const float target = level * (1.0f - 0.55f * shade) * 0.85f;
        const float delay = 16.0f + 15.0f * away;
        const float smooth = 1.0f - expf(-6.2831853f * 16000.0f * cut *
                                         (1.0f - 0.80f * shade) / RATE);
        if (v->fresh) v->ear_gain[e] = target;
        const float step = (target - v->ear_gain[e]) / BLOCK;
        const uint32_t whole = (uint32_t)delay;
        const float part = delay - (float)whole;
        uint32_t at = v->history_at;
        for (int i = 0; i < BLOCK; ++i) {
            if (!e) v->history[at % EAR_DELAY] = mono[i];
            /* The second ear replays history the first has just written. */
            const float now = i >= (int)whole ? mono[i - (int)whole]
                              : v->history[(at + EAR_DELAY - whole) % EAR_DELAY];
            const float then = i > (int)whole ? mono[i - (int)whole - 1]
                               : v->history[(at + EAR_DELAY - whole - 1) % EAR_DELAY];
            v->ear_low[e] += (now + (then - now) * part - v->ear_low[e]) * smooth;
            v->ear_gain[e] += step;
            ear[e][i] += v->ear_low[e] * v->ear_gain[e];
            ++at;
        }
        if (e) v->history_at = at;
    }
}

static void room(const float *send, float *left, float *right) {
    static const uint32_t delay[LINES] = {1031, 1327, 1523, 1871,
                                          2053, 2311, 2617, 2903};
    float feedback[LINES];
    for (int l = 0; l < LINES; ++l)
        feedback[l] = powf(10.0f, -3.0f * (float)delay[l] /
                                      (fmaxf(s_room_decay, 0.05f) * RATE));
    for (int i = 0; i < BLOCK; ++i) {
        float x[LINES], sum = 0.0f;
        for (int l = 0; l < LINES; ++l) {
            const float out =
                s_lines[l][(s_line_at + LINE_FRAMES - delay[l]) % LINE_FRAMES];
            s_damp[l] += (out - s_damp[l]) * 0.55f;
            x[l] = s_damp[l] * feedback[l];
            sum += x[l];
        }
        float wet[2] = {0.0f, 0.0f};
        for (int l = 0; l < LINES; ++l) {
            /* Householder reflection: lossless, and every line feeds all. */
            s_lines[l][s_line_at] = send[i] + x[l] - sum * (2.0f / LINES);
            wet[l & 1] += (l & 2 ? -x[l] : x[l]);
        }
        s_line_at = (s_line_at + 1u) % LINE_FRAMES;
        left[i] += wet[0] * s_room_level;
        right[i] += wet[1] * s_room_level;
    }
}

/// Mixing

/* Reads one block, resampled, and advances the voice. False when it ends. */
/* `far` is the same loop half a turn away: alike, yet unrelated, so that a wide
 * voice fills both ears without sitting inside the head. */
static bool fetch(Voice *v, float *mono, float *far) {
    const float step = (v->target - v->gain) / BLOCK;
    const float bend = (v->shift_goal - v->shift) * 0.2f / BLOCK;
    /* The surface turns back nearly all that meets it, from either side. */
    const float across = v->desc.local ? 0.0f : v->desc.wet ? 1.0f - s_under : s_under;
    const float murk = v->desc.wet && s_under > 0.5f ? 1.0f : v->clear_goal;
    const float haze = (murk + (0.055f - murk) * across - v->clear) * 0.2f / BLOCK;
    if (v->fill) {
        const uint64_t need = (uint64_t)fmax(v->cursor, 0.0) + 2u +
                              (uint64_t)(BLOCK * v->desc.pitch * fmaxf(v->shift, v->shift_goal));
        while (v->written < need && need < v->written + RING - RING_FAR - OBS_VOICE_CHUNK) {
            v->fill(v->live, v->samples + v->written % RING, OBS_VOICE_CHUNK);
            v->written += OBS_VOICE_CHUNK;
        }
    }
    bool alive = true;
    for (int i = 0; i < BLOCK; ++i) {
        v->shift += bend;
        v->clear += haze;
        if (v->cursor < 0.0) {
            mono[i] = 0.0f;
            v->cursor += 1.0;
            continue;
        }
        const uint64_t whole = (uint64_t)v->cursor;
        const uint32_t a = (uint32_t)(v->fill ? whole % RING : whole);
        if (!v->fill && whole >= v->frames) {
            mono[i] = 0.0f;
            alive = false;
            continue;
        }
        const uint32_t b = a + 1 < v->frames ? a + 1 : v->desc.loop ? 0 : a;
        const float t = (float)(v->cursor - (double)whole);
        v->gain += step;
        v->dulled += ((v->samples[a] + (v->samples[b] - v->samples[a]) * t) * v->gain -
                      v->dulled) * v->clear;
        mono[i] = v->dulled;
        if (far) {
            const float x = v->samples[(a + (v->fill ? RING - RING_FAR : v->frames / 2u)) % v->frames] * v->gain;
            v->dulled_far += (x - v->dulled_far) * v->clear;
            far[i] = v->dulled_far;
        }
        v->cursor += (double)(v->desc.pitch * v->shift);
        if (v->desc.loop && !v->fill && v->cursor >= (double)v->frames)
            v->cursor -= (double)v->frames;
    }
    v->gain = v->target;
    return alive && !v->stopping;
}

/* One value that is no number would echo for ever, and nothing else be heard. */
static bool sane(const float *x) {
    float sum = 0.0f;
    for (int k = 0; k < BLOCK; ++k) sum += fabsf(x[k]);
    return isfinite(sum);
}

/// Meters

static struct { float a1, a2, b, y1, y2, x1, x2, level; } s_bands[OBS_SPATIAL_BANDS];
static uint32_t s_heard[OBS_SPATIAL_BANDS]; /* atomic, as bits of a float */

#define TAP 16384u
static float s_tap[TAP]; /* one writer; readers stay well behind it */
static uint64_t s_tapped;

static void measure(const float *stereo) {
    const uint64_t at = __atomic_load_n(&s_tapped, __ATOMIC_RELAXED);
    for (uint32_t k = 0; k < BLOCK; ++k) {
        const float x = 0.5f * (stereo[2 * k] + stereo[2 * k + 1]);
        __atomic_store(&s_tap[(at + k) % TAP], &x, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&s_tapped, at + BLOCK, __ATOMIC_RELEASE);
    if (s_bands[0].b == 0.0f)
        for (int i = 0; i < OBS_SPATIAL_BANDS; ++i) {
            const float hz = 40.0f * powf(300.0f, (float)i / (OBS_SPATIAL_BANDS - 1));
            const float w = 6.2831853f * hz / AUDIO_SAMPLE_RATE, alpha = 0.21f * sinf(w);
            s_bands[i].b = alpha / (1.0f + alpha);
            s_bands[i].a1 = -2.0f * cosf(w) / (1.0f + alpha);
            s_bands[i].a2 = (1.0f - alpha) / (1.0f + alpha);
        }
    for (int i = 0; i < OBS_SPATIAL_BANDS; ++i) {
        float peak = 0.0f, y1 = s_bands[i].y1, y2 = s_bands[i].y2, x1 = s_bands[i].x1, x2 = s_bands[i].x2;
        for (int k = 0; k < BLOCK; ++k) {
            const float x = 0.5f * (stereo[2 * k] + stereo[2 * k + 1]);
            const float y = s_bands[i].b * (x - x2) - s_bands[i].a1 * y1 - s_bands[i].a2 * y2;
            x2 = x1, x1 = x, y2 = y1, y1 = y;
            peak = fmaxf(peak, fabsf(y));
        }
        if (!isfinite(y1)) y1 = y2 = x1 = x2 = peak = 0.0f;
        s_bands[i].y1 = y1, s_bands[i].y2 = y2, s_bands[i].x1 = x1, s_bands[i].x2 = x2;
        s_bands[i].level = fmaxf(peak, s_bands[i].level * expf(-(float)BLOCK / (0.28f * AUDIO_SAMPLE_RATE)));
        const union { float f; uint32_t u; } bits = {s_bands[i].level};
        __atomic_store_n(&s_heard[i], bits.u, __ATOMIC_RELAXED);
    }
}

void obs_spatial_bands(float levels[OBS_SPATIAL_BANDS]) {
    for (int i = 0; i < OBS_SPATIAL_BANDS; ++i) {
        union { uint32_t u; float f; } v = {__atomic_load_n(&s_heard[i], __ATOMIC_RELAXED)};
        levels[i] = v.f;
    }
}

uint32_t obs_spatial_heard(uint64_t *cursor, float *mono, uint32_t most) {
    const uint64_t end = __atomic_load_n(&s_tapped, __ATOMIC_ACQUIRE);
    if (*cursor > end || end - *cursor > TAP / 2)
        *cursor = end > TAP / 2 ? end - TAP / 2 : 0;
    uint32_t n = 0;
    for (; n < most && *cursor < end; ++n, ++*cursor)
        __atomic_load(&s_tap[*cursor % TAP], &mono[n], __ATOMIC_RELAXED);
    return n;
}

static void render_block(float *stereo) {
    float immersed;
    __atomic_load(&s_immersed, &immersed, __ATOMIC_RELAXED);
    s_under += (immersed - s_under) * 0.12f;
    float left[BLOCK] = {0}, right[BLOCK] = {0}, send[BLOCK] = {0}, mono[BLOCK], far[BLOCK];
    const float *f = s_ears.forward, *u = s_ears.up;
    const float r[3] = {f[1] * u[2] - f[2] * u[1], f[2] * u[0] - f[0] * u[2],
                        f[0] * u[1] - f[1] * u[0]};
    for (uint32_t i = 0; i < VOICES; ++i) {
        Voice *v = &s_voices[i];
        if (v->state != PLAYING) continue;
        const float spread = v->desc.loop && !v->desc.local
                                 ? fminf(fmaxf(v->desc.spread, 0.0f), 1.0f) : 0.0f;
        const bool alive = fetch(v, mono, spread > 0.0f ? far : NULL);
        if (!sane(mono) || (spread > 0.0f && !sane(far)) ||
            !isfinite(v->desc.position[0] + v->desc.position[1] + v->desc.position[2] +
                      v->distance_gain)) {
            v->state = FINISHED;
            v->fill = NULL;
            continue;
        }
        float shared = 1.0f;
        if (!v->desc.local) {
            const float lost = v->desc.wet ? 1.0f - s_under : s_under;
            for (int k = 0; k < BLOCK; ++k) {
                mono[k] *= 1.0f - 0.72f * lost;
                if (spread > 0.0f) far[k] *= 1.0f - 0.72f * lost;
            }
        }
        if (v->desc.local) {
            for (int k = 0; k < BLOCK; ++k) {
                left[k] += mono[k] * 0.7f;
                right[k] += mono[k] * 0.7f;
            }
        } else {
            float to[3], point[BLOCK];
            for (int k = 0; k < BLOCK; ++k) point[k] = mono[k] * (1.0f - spread);
            for (int a = 0; a < 3; ++a)
                to[a] = v->desc.position[a] - s_ears.position[a];
            const float distance = sqrtf(dot3(to, to));
            const float scale = distance > 0.05f ? 1.0f / distance : 0.0f;
            /* Right, up and backwards, as both backends expect. */
            float direction[3] = {dot3(to, r) * scale, dot3(to, u) * scale,
                                  -dot3(to, f) * scale};
            if (scale == 0.0f) direction[2] = -1.0f;
            /* Within arm's reach a point fills the head; under water all does. */
            const float near = fminf(fmaxf((distance - 0.12f) / 0.5f, 0.0f), 1.0f);
            const float placed = s_binaural ? (0.35f + 0.65f * near) * (1.0f - 0.8f * s_under) : 0.0f;
            if (s_steam) {
                if (v->fresh) obs_steam_voice_reset(i);
                obs_steam_voice_apply(i, point, direction, placed, left, right,
                                      &shared);
            } else {
                direction[0] *= placed;
                pan(v, point, direction, left, right);
                shared = 0.3f + 0.7f * v->openness;
            }
            if (spread > 0.0f) {
                const float wide = 0.6f * spread * v->distance_gain * shared;
                for (int k = 0; k < BLOCK; ++k) {
                    left[k] += mono[k] * wide;
                    right[k] += far[k] * wide;
                }
            }
            /* Reverberation thins out far more slowly than the direct sound. */
            shared *= sqrtf(v->distance_gain);
        }
        v->fresh = false;
        const float wet = fmaxf(v->desc.reverb, 0.0f) * shared;
        for (int k = 0; k < BLOCK; ++k) send[k] += mono[k] * wet;
        if (!alive) v->state = FINISHED;
    }
    /* Small rooms would answer a step with a boom: what is lowest stays dry. */
    for (int k = 0; k < BLOCK; ++k) {
        s_boom += (send[k] - s_boom) * 0.0195f; /* 150 Hz */
        s_boom_low += (s_boom - s_boom_low) * 0.0195f;
        send[k] -= 2.0f * s_boom - s_boom_low; /* two poles */
    }
    if (s_steam)
        obs_steam_reverb_apply(send, &s_ears, s_binaural, s_reverb, left, right);
    else if (s_reverb > 0.0f)
        room(send, left, right);
    if (!sane(left) || !sane(right)) {
        memset(left, 0, sizeof(left));
        memset(right, 0, sizeof(right));
        memset(s_lines, 0, sizeof(s_lines));
        memset(s_damp, 0, sizeof(s_damp));
        s_boom = s_boom_low = 0.0f;
        for (uint32_t i = 0; s_steam && i < VOICES; ++i) obs_steam_voice_reset(i);
        if (s_steam) obs_steam_room_reset();
    }
    for (int k = 0; k < BLOCK; ++k) {
        stereo[2 * k] = left[k] * s_volume;
        stereo[2 * k + 1] = right[k] * s_volume;
    }
    measure(stereo);
}

/* However much happens at once, it bends instead of breaking: nothing changes
 * up to four fifths, and full scale is never passed. */
static float bend(float x) {
    const float a = fabsf(x);
    return a <= 0.8f ? x : copysignf(0.8f + 0.2f * tanhf((a - 0.8f) / 0.2f), x);
}

void obs_spatial_render(float *stereo, uint32_t frames) {
    pthread_mutex_lock(&s_lock);
    while (s_ready && frames) {
        if (s_pending_at == BLOCK) {
            render_block(s_pending);
            s_pending_at = 0;
        }
        const uint32_t left = BLOCK - s_pending_at;
        const uint32_t count = frames < left ? frames : left;
        for (uint32_t i = 0; i < count * 2; ++i)
            stereo[i] += bend(s_pending[s_pending_at * 2 + i]);
        stereo += count * 2;
        s_pending_at += count;
        frames -= count;
    }
    pthread_mutex_unlock(&s_lock);
}
