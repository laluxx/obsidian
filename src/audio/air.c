/// air — what a place sounds like when nothing happens in it, made as it goes
#include "air.h"
#include "audio.h"

#include <math.h>
#include <string.h>

#define RATE ((float)AUDIO_SAMPLE_RATE)
#define TAU 6.2831853f
#define PIECE 64u /* frames between two looks at where things are going */

static float unit(uint32_t *state) {
    *state = *state * 1664525u + 1013904223u;
    return (float)(*state >> 8) / 16777216.0f;
}

void obs_air_start(ObsAirStream *a, uint32_t seed) {
    memset(a, 0, sizeof(*a));
    a->random = seed * 2654435761u + 1u;
    for (int n = 0; n < OBS_AIR_NOTES; ++n)
        for (int p = 0; p < OBS_AIR_PARTS; ++p) {
            const float turn = TAU * unit(&a->random);
            a->notes[n].re[p] = cosf(turn);
            a->notes[n].im[p] = sinf(turn);
            a->notes[n].swell[p] = TAU * unit(&a->random);
            a->notes[n].rate[p] = 0.6f + 0.8f * unit(&a->random);
        }
}

void obs_air_set(ObsAirStream *a, const ObsAirTone *t) {
    static const ObsAirTone silence = {0};
    t = t ? t : &silence;
    if (t != &silence) /* the chord may fade out as itself */
        for (int n = 0; n < OBS_AIR_NOTES; ++n)
            atomic_store_explicit(&a->want.hz[n], t->hz[n], memory_order_relaxed);
    atomic_store_explicit(&a->want.tone, t->tone, memory_order_relaxed);
    atomic_store_explicit(&a->want.breath, t->breath, memory_order_relaxed);
    if (t != &silence) {
        atomic_store_explicit(&a->want.bright, t->bright, memory_order_relaxed);
        atomic_store_explicit(&a->want.pace, t->pace, memory_order_relaxed);
    }
}

static float want(const _Atomic float *x) { return atomic_load_explicit(x, memory_order_relaxed); }

static void sing(ObsAirStream *a, float *mono, uint32_t frames, float pace) {
    const float span = (float)frames / RATE;
    for (int n = 0; n < OBS_AIR_NOTES; ++n) {
        const float hz = want(&a->want.hz[n]);
        const bool other = fabsf(hz - a->notes[n].hz) > 0.01f;
        /* The low ones move first; nobody hears the seam. */
        const float to = other || hz <= 0.0f ? 0.0f : 1.0f, before = a->notes[n].level;
        const float seconds = to > 0.0f ? 1.6f + 0.35f * (float)n : 0.45f + 0.18f * (float)n;
        float now = before + (to > before ? 1.0f : -1.0f) * span / seconds;
        now = fminf(fmaxf(now, 0.0f), 1.0f);
        a->notes[n].level = now;
        if (other && now <= 0.0f)
            a->notes[n].hz = hz;
        if ((before <= 0.0f && now <= 0.0f) || a->notes[n].hz <= 0.0f)
            continue;
        const float each = 0.30f / (float)OBS_AIR_NOTES / (1.0f + a->notes[n].hz / 400.0f);
        for (int p = 0; p < OBS_AIR_PARTS; ++p) {
            const float turn = TAU * a->notes[n].hz * (1.0f + 0.0013f * (float)(p - 1)) / RATE;
            const float c = cosf(turn), s = sinf(turn);
            float *swell = &a->notes[n].swell[p];
            const float up0 = 0.5f + 0.5f * sinf(*swell);
            *swell = fmodf(*swell + TAU * pace * a->notes[n].rate[p] / 60.0f * span, TAU);
            const float up1 = 0.5f + 0.5f * sinf(*swell);
            const float from = each * up0 * up0 * before * before, till = each * up1 * up1 * now * now;
            float re = a->notes[n].re[p], im = a->notes[n].im[p];
            for (uint32_t i = 0; i < frames; ++i) {
                const float k = (float)i / (float)frames, r = re * c - im * s;
                im = re * s + im * c;
                re = r;
                mono[i] += a->tone * (from + (till - from) * k) * im;
            }
            const float whole = 1.0f / sqrtf(re * re + im * im); /* rounding adds up */
            a->notes[n].re[p] = re * whole;
            a->notes[n].im[p] = im * whole;
        }
    }
}

static void breathe(ObsAirStream *a, float *mono, uint32_t frames) {
    if (a->breath < 1.0e-5f)
        return;
    if (unit(&a->random) < (float)frames / RATE / 2.5f)
        a->gust_to = unit(&a->random);
    a->gust += (a->gust_to - a->gust) * (1.0f - expf(-(float)frames / RATE / 1.3f));
    const float cut = 1.0f - expf(-TAU * (90.0f + 2600.0f * a->bright * a->bright) * (0.75f + 0.5f * a->gust) / RATE);
    const float level = a->breath * (0.7f + 0.6f * a->gust) * (1.5f - 1.1f * a->bright);
    for (uint32_t i = 0; i < frames; ++i) {
        const float x = 2.0f * unit(&a->random) - 1.0f;
        a->low += (x - a->low) * cut;
        a->lower += (a->low - a->lower) * cut;
        a->rest += (a->lower - a->rest) * 0.004f;
        mono[i] += level * (a->lower - a->rest);
    }
}

void obs_air_fill(void *state, float *mono, uint32_t frames) {
    ObsAirStream *a = state;
    memset(mono, 0, frames * sizeof(*mono));
    const float pace = fmaxf(want(&a->want.pace), 1.0f);
    for (uint32_t at = 0; at < frames; at += PIECE) {
        const uint32_t n = frames - at < PIECE ? frames - at : PIECE;
        const float ease = 1.0f - expf(-(float)n / RATE / 0.9f);
        a->tone += (want(&a->want.tone) - a->tone) * ease;
        a->breath += (want(&a->want.breath) - a->breath) * ease;
        a->bright += (want(&a->want.bright) - a->bright) * ease;
        if (a->tone > 1.0e-5f)
            sing(a, mono + at, n, pace);
        breathe(a, mono + at, n);
    }
}
